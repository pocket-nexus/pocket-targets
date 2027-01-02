#ifndef POCKET_DSI_INPUT_SOURCE_H
#define POCKET_DSI_INPUT_SOURCE_H
#include <pocket_runtime.h>

/* The DS key register's bit positions, as libnds' keysHeld() reports them. */
#define POCKET_DSI_KEY_A (1u << 0)
#define POCKET_DSI_KEY_B (1u << 1)
#define POCKET_DSI_KEY_SELECT (1u << 2)
#define POCKET_DSI_KEY_START (1u << 3)
#define POCKET_DSI_KEY_RIGHT (1u << 4)
#define POCKET_DSI_KEY_LEFT (1u << 5)
#define POCKET_DSI_KEY_UP (1u << 6)
#define POCKET_DSI_KEY_DOWN (1u << 7)
#define POCKET_DSI_KEY_R (1u << 8)
#define POCKET_DSI_KEY_L (1u << 9)
#define POCKET_DSI_KEY_X (1u << 10)
#define POCKET_DSI_KEY_Y (1u << 11)
#define POCKET_DSI_KEY_TOUCH (1u << 12)

/* The touch panel's packed contact: y in bits 9..17, x in bits 0..8. */
#define POCKET_DSI_TOUCH_MAX 511u

typedef struct {
  uint32_t buttons;
  pocket_contact contacts[1];
  size_t contact_count;
} pocket_dsi_input_source;

/* The contract buttons for held DS keys: A/B/X/Y are CIRCLE/CROSS/TRIANGLE/SQUARE, the
 * positions the PSP's mask gives the same controls on the other handhelds. */
uint32_t pocket_dsi_buttons_from_keys(uint32_t keys);
/* One touch contact in the packed form pocket_dsi_input_source_set reads. */
uint32_t pocket_dsi_touch_pack(uint32_t x, uint32_t y);

/* Program policy supplies held facts; Runtime derives edges and hit tests. The DSi has no analog
 * axes, so the source advertises buttons and one touch contact only. */
void pocket_dsi_input_source_set(pocket_dsi_input_source *, uint32_t buttons,
  const uint32_t *touches, size_t count);
const pocket_input_source_v1 *pocket_dsi_input_source_vtable(void);

#endif
