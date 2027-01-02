#ifndef POCKET_DSI_INPUT_H
#define POCKET_DSI_INPUT_H
#include "input_source.h"

/* Reads the keys and the touch panel into the input source, once per frame. */
void pocket_dsi_poll_input(pocket_dsi_input_source *input);

#endif
