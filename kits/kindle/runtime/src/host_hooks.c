/* SPDX-License-Identifier: MIT */
/* POSIX host hooks required by no_std libpocket_archive.a and monotonic clock helpers. */
#ifndef _POSIX_C_SOURCE
#define _POSIX_C_SOURCE 200809L
#endif

#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "pocket_kindle/app.h"
#include "pocket_runtime.h"

void *pocket_host_alloc(size_t size, size_t align) {
  size_t n = size ? size : 1u;
  size_t a = align < sizeof(void *) ? sizeof(void *) : align;
  /* Ensure power-of-two alignment for posix_memalign. */
  if ((a & (a - 1u)) != 0u) {
    return NULL;
  }
  void *ptr = NULL;
  if (posix_memalign(&ptr, a, n) != 0) {
    return NULL;
  }
  return ptr;
}

void *pocket_host_realloc(void *pointer, size_t old_size, size_t align, size_t new_size) {
  if (pointer == NULL) {
    return pocket_host_alloc(new_size, align);
  }
  void *next = pocket_host_alloc(new_size, align);
  if (next == NULL) {
    return NULL;
  }
  size_t copy = old_size < new_size ? old_size : new_size;
  if (copy > 0u) {
    memcpy(next, pointer, copy);
  }
  free(pointer);
  return next;
}

void pocket_host_free(void *pointer, size_t size, size_t align) {
  (void)size;
  (void)align;
  free(pointer);
}

void pocket_host_log(int32_t level, const char *message, size_t length) {
  if (message == NULL || length == 0u) {
    return;
  }
  fprintf(stderr, "[PocketJS:%d] %.*s\n", (int)level, (int)length, message);
}

void pocket_host_panic(const char *message, size_t length) {
  if (message != NULL && length > 0u) {
    fprintf(stderr, "[PocketJS PANIC] %.*s\n", (int)length, message);
  } else {
    fprintf(stderr, "[PocketJS PANIC]\n");
  }
  fflush(stderr);
  abort();
}

void pocket_host_boot_stage(int32_t stage) { (void)stage; }

/* Precompiled Rust `alloc` retains an unreachable reference to `_Unwind_Resume`
 * even when the crate builds with `panic=abort`; abort if ever reached. */
void _Unwind_Resume(void *exception);
void _Unwind_Resume(void *exception) {
  (void)exception;
  pocket_host_panic("unexpected unwind", 17u);
}

uint64_t pocket_kindle_now_us(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000ull + (uint64_t)(ts.tv_nsec / 1000l);
}

void pocket_kindle_sleep_us(uint64_t us) {
  if (us == 0u) {
    return;
  }
  struct timespec req;
  req.tv_sec = (time_t)(us / 1000000ull);
  req.tv_nsec = (long)((us % 1000000ull) * 1000ull);
  while (nanosleep(&req, &req) == -1 && errno == EINTR) {
    /* keep remaining sleep unless caller breaks loop via signal flag */
    break;
  }
}
