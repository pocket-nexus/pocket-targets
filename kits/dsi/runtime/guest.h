#ifndef POCKET_DSI_GUEST_H
#define POCKET_DSI_GUEST_H
#include <pocket_runtime.h>
#include <stddef.h>

/* The QuickJS guest the DSi runs the application in: a JS runtime and context, attached to
 * PocketJS's guest-quickjs binding. The host installs the application's natives on the context
 * before the runtime boots. */
typedef struct pocket_dsi_guest pocket_dsi_guest;

pocket_dsi_guest *pocket_dsi_guest_create(size_t heap_limit, size_t stack_limit);
void pocket_dsi_guest_destroy(pocket_dsi_guest *guest);
struct JSContext *pocket_dsi_guest_context(pocket_dsi_guest *guest);
const char *pocket_dsi_guest_error(const pocket_dsi_guest *guest);
const pocket_guest_v1 *pocket_dsi_guest_vtable(void);

#endif
