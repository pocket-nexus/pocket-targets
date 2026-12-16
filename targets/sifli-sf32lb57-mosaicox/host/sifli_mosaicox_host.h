/* SPDX-License-Identifier: MIT */
#pragma once
#include "pocket/sifli.h"
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Accessors for composed native plugins on SF32LB57 MosaicoX. */
pocket_runtime *sifli_mosaicox_runtime(void);
pocket_sifli_display *sifli_mosaicox_display(void);
pocket_sifli_epic *sifli_mosaicox_epic(void);
pocket_sifli_guest *sifli_mosaicox_guest(void);
uint32_t sifli_mosaicox_cpu_mhz(void);

/* Register an additional PocketJS input source during `init` (before boot). */
bool sifli_mosaicox_register_input(const pocket_input_source_v1 *vtable,
                                   void *context);

#ifdef __cplusplus
}
#endif
