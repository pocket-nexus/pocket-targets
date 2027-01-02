/* SPDX-License-Identifier: MIT */
/* Runs a function on another stack. The ARM9's user stack is DTCM, too small for the runtime's boot,
 * so the host moves sp to a buffer in main RAM for the duration of the call.
 *
 *   int pocket_dsi_run_on_stack(uintptr_t top, int (*fn)(void));
 *
 * r0 is the new stack top and r1 the function; the call's result returns in r0. ARMv5TE has blx. */
    .section .text.pocket_dsi_run_on_stack, "ax"
    .global pocket_dsi_run_on_stack
    .type pocket_dsi_run_on_stack, %function
    .arm
pocket_dsi_run_on_stack:
    push {r4, lr}
    mov r4, sp
    mov sp, r0
    blx r1
    mov sp, r4
    pop {r4, lr}
    bx lr
    .size pocket_dsi_run_on_stack, . - pocket_dsi_run_on_stack
