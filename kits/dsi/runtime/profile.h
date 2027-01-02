#ifndef POCKET_DSI_PROFILE_H
#define POCKET_DSI_PROFILE_H
#include <stdint.h>

/* Frame phases, in loop order. PROFILE=1 builds show them on the bottom screen. The tick is the
 * runtime's advance and present; the present's conversion runs inside the displays' flush. */
enum {
  PROFILE_WAIT,
  PROFILE_INPUT,
  PROFILE_TICK,
  PROFILE_PHASES
};

#ifdef POCKET_PROFILE
void profile_start(void);
void profile_split(int phase);
void profile_frame(uint16_t *bottom);
#else
#define profile_start() ((void)0)
#define profile_split(phase) ((void)0)
#define profile_frame(bottom) ((void)0)
#endif

#endif
