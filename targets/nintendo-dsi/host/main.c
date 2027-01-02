/* SPDX-License-Identifier: MIT */
/* Nintendo DSi (ARM9, libnds) PocketJS host over the C SDK archive. See README.md.
 *
 * The runtime draws both screens through CPU displays (kits/dsi/runtime/display.c), and each display
 * writes its flushed rectangles to its screen. A PROFILE=1 build gives the bottom screen to the
 * profile overlay instead: its display has no screen, so the overlay is the only thing there. Each vblank
 * runs one frame: advance the core and the guest, then present, whose flush converts the changed
 * rectangles into VRAM. The application bundle comes from the ROM's slot (kits/dsi/runtime/bundle.c).
 * The ROM is DSi-only (unit code 0x03): the runtime's code needs the DSi's second load region. */
#include <nds.h>
#include <stdio.h>
#include <string.h>
#include "bundle.h"
#include "display.h"
#include "guest.h"
#include "input.h"
#include "input_source.h"
#include "package_source.h"
#include "pocket_profile.h"
#include "pocket_modules_gen.h"
#include "pocket_runtime.h"
#include "profile.h"
#include "quickjs.h"

#define WIDTH 256
#define HEIGHT 192
/* The guest's heap and the runtime's both stay under 6 MiB; the ARM9 has 4 MiB of main RAM and the
 * DSi's 16 MiB hold the rest. */
#define HEAP_LIMIT (6u * 1024u * 1024u)
#define STACK_LIMIT (256u * 1024u)
#define FRAME_BUFFER_BUDGET (WIDTH * HEIGHT * 2u * 2u)

/* The ARM9's user stack is DTCM, about 15 KB, too small for the runtime's boot, so the host runs on
 * a buffer in main RAM. */
static uint8_t host_stack[256 * 1024] __attribute__((aligned(8)));
static uint8_t top_pixels[WIDTH * HEIGHT * 2] __attribute__((aligned(4)));
static uint8_t bottom_pixels[WIDTH * HEIGHT * 2] __attribute__((aligned(4)));
__attribute__((used, noinline)) int host_main(void);

/* kits/dsi/runtime/start.S: runs host_main with sp at the top of host_stack. */
int pocket_dsi_run_on_stack(uintptr_t top, int (*fn)(void));

int main(void) {
  return pocket_dsi_run_on_stack((uintptr_t)(host_stack + sizeof host_stack), host_main);
}

/* A failure is logged to stderr (no console on the DS, so this is for harnesses) and shows a yellow
 * top screen until START. */
static void fail(const char *message) {
  fprintf(stderr, "%s\n", message);
  uint16_t *top = bgGetGfxPtr(3);
  for (int i = 0; i < WIDTH * HEIGHT; i++) top[i] = RGB15(31, 31, 0) | BIT(15);
  while (pmMainLoop()) {
    swiWaitForVBlank();
    scanKeys();
    if (keysDown() & KEY_START) break;
  }
}

__attribute__((used, noinline)) int host_main(void) {
  char failure[256] = "DSi graphics initialization failed";
  pocket_dsi_input_source input = {0};
  pocket_dsi_display primary, auxiliary;
  pocket_dsi_guest *guest = NULL;
  pocket_runtime *runtime = NULL;
  int result = 1;

  videoSetMode(MODE_5_2D);
  videoSetModeSub(MODE_5_2D);
  vramSetBankA(VRAM_A_MAIN_BG);
  vramSetBankC(VRAM_C_SUB_BG);
  bgInit(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
  bgInitSub(3, BgType_Bmp16, BgSize_B16_256x256, 0, 0);
  pocket_dsi_display_init(&primary, POCKET_DISPLAY_ROLE_PRIMARY, WIDTH, HEIGHT, bgGetGfxPtr(3), top_pixels,
    POCKET_DISPLAY_ROLE_PRIMARY);
  /* The bottom screen shows the runtime's output, or the profile overlay when PROFILE=1 builds draw it. */
  pocket_dsi_display_init(&auxiliary, POCKET_DISPLAY_ROLE_AUXILIARY, WIDTH, HEIGHT,
#ifdef POCKET_PROFILE
    NULL,
#else
    (uint16_t *)BG_GFX_SUB,
#endif
    bottom_pixels, POCKET_DISPLAY_ROLE_AUXILIARY);

  const uint8_t *bundle = NULL;
  size_t bundle_length = 0;
  snprintf(failure, sizeof failure,
    "This ROM has no application bundle. Pack one: pocket pack --target nintendo-dsi");
  if (!pocket_dsi_bundle_view(&bundle, &bundle_length)) goto done;
  pocket_dsi_memory_source source = {.bytes = bundle, .length = bundle_length};

  snprintf(failure, sizeof failure, "DSi Runtime initialization failed");
  guest = pocket_dsi_guest_create(HEAP_LIMIT, STACK_LIMIT);
  if (!guest) goto done;
  if (pocket_modules_has_on_guest_ready()) pocket_modules_on_guest_ready(NULL, pocket_dsi_guest_context(guest));

  pocket_runtime_config config;
  memset(&config, 0, sizeof config);
  config.struct_size = sizeof config;
  memcpy(config.profile_hash, pocket_profile.profile_hash, sizeof config.profile_hash);
  config.host_abi = pocket_profile.host_abi;
  config.tick_hz = pocket_profile.tick_hz;
  config.heap_limit = HEAP_LIMIT;
  config.frame_buffer_budget = FRAME_BUFFER_BUDGET;
  config.profile = pocket_profile.facts;
  runtime = pocket_runtime_create(&config);
  if (!runtime) goto done;

  snprintf(failure, sizeof failure, "Driver registration failed");
  if (pocket_runtime_set_package_source(runtime, pocket_dsi_memory_source_vtable(), &source) ||
      pocket_runtime_set_guest(runtime, pocket_dsi_guest_vtable(), guest) ||
      pocket_runtime_add_display(runtime, pocket_dsi_display_vtable(), &primary, POCKET_RENDERER_SOFTWARE) ||
      pocket_runtime_add_display(runtime, pocket_dsi_display_vtable(), &auxiliary, POCKET_RENDERER_SOFTWARE) ||
      pocket_runtime_add_input_source(runtime, pocket_dsi_input_source_vtable(), &input))
    goto done;

  pocket_modules_init();
  pocket_dsi_poll_input(&input);
  snprintf(failure, sizeof failure, "Package admission or guest boot failed");
  if (pocket_runtime_boot_deferred(runtime)) {
    snprintf(failure, sizeof failure, "%s", pocket_dsi_guest_error(guest));
    goto done;
  }
  snprintf(failure, sizeof failure, "First frame failed");
  if (pocket_runtime_present(runtime) || pocket_runtime_complete_presentation(runtime)) goto done;
  pocket_modules_after_frame(NULL, POCKET_STATUS_OK);

  profile_start();
  while (pmMainLoop()) {
    swiWaitForVBlank();
    profile_split(PROFILE_WAIT);
    pocket_dsi_poll_input(&input);
    profile_split(PROFILE_INPUT);
    pocket_modules_before_frame(NULL);
    if (pocket_runtime_advance(runtime)) {
      snprintf(failure, sizeof failure, "Runtime advance failed");
      goto done;
    }
    profile_split(PROFILE_ADVANCE);
    if (pocket_runtime_present(runtime)) {
      snprintf(failure, sizeof failure, "Runtime present failed");
      goto done;
    }
    profile_split(PROFILE_PRESENT);
    pocket_modules_after_frame(NULL, POCKET_STATUS_OK);
    profile_frame(BG_GFX_SUB);
  }
  result = 0;

done:
  if (result && guest && pocket_dsi_guest_error(guest)[0])
    snprintf(failure, sizeof failure, "%s", pocket_dsi_guest_error(guest));
  /* The runtime ends its guest callbacks before the guest's contexts die. */
  if (runtime) pocket_runtime_destroy(runtime);
  pocket_dsi_guest_destroy(guest);
  if (result) fail(failure);
  return result;
}
