#ifndef POCKET_DSI_DISPLAY_H
#define POCKET_DSI_DISPLAY_H
#include <pocket_drivers.h>
#include <stdbool.h>
#include <stdint.h>

/* One of the DSi's screens as a CPU display. A NULL screen makes its flush convert nothing. The runtime's software renderer writes RGBA8888
 * pixels into the surface it acquires, and flush converts the flushed rectangles into the
 * screen's 15-bit pixels, so the pixels reach the screen in the same step that finishes them. */
typedef struct {
  uint32_t role, width, height;
  uint16_t *screen;
  uint8_t *pixels;
  pocket_rect region;
  pocket_surface surface;
  uint64_t id, token;
  bool acquired, pending;
} pocket_dsi_display;

const pocket_display_output_v1 *pocket_dsi_display_vtable(void);
void pocket_dsi_display_init(pocket_dsi_display *display, uint32_t role, uint32_t width,
  uint32_t height, uint16_t *screen, uint8_t *pixels, uint64_t id);

#endif
