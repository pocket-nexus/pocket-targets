/* SPDX-License-Identifier: MIT */
/* The host test advances the panel explicitly. No interrupts or DMA. */
#pragma once
#define EPD_FRAME_CODE(name) name
static inline void epd_port_start(void) {}
static inline void epd_port_lock(void) {}
static inline void epd_port_unlock(void) {}
static inline uint32_t epd_port_mask(void) { return 0; }
static inline void epd_port_unmask(uint32_t level) { (void)level; }
static inline void epd_port_clean(const uint8_t *data, size_t stride, uint32_t rows) {
  (void)data;
  (void)stride;
  (void)rows;
}
static inline void epd_port_clean_all(const uint8_t *data, size_t size) {
  (void)data;
  (void)size;
}
