#ifndef POCKET_DSI_PROFILE_H
#define POCKET_DSI_PROFILE_H
#include <stdint.h>

/* Frame phases, in loop order. PROFILE=1 builds show them on the bottom screen. The advance is the
 * guest frame and the core; the present is the software render and the displays' flush, which
 * converts the changed rectangles into VRAM. */
enum {
  PROFILE_WAIT,
  PROFILE_INPUT,
  PROFILE_ADVANCE,
  PROFILE_PRESENT,
  /* Inside PRESENT: the flush's conversion of the changed rectangles into VRAM. Not summed. */
  PROFILE_CONVERT,
  PROFILE_PHASES
};
#define PROFILE_SUMMED 4

#ifdef POCKET_PROFILE
void profile_start(void);
void profile_split(int phase);
void profile_frame(uint16_t *bottom);
uint32_t profile_now(void);
void profile_add(int phase, uint32_t start);
void profile_damage(uint32_t pixels);
#else
#define profile_start() ((void)0)
#define profile_split(phase) ((void)0)
#define profile_frame(bottom) ((void)0)
#define profile_now() 0u
#define profile_add(phase, start) ((void)0)
#define profile_damage(pixels) ((void)0)
#endif

#endif
