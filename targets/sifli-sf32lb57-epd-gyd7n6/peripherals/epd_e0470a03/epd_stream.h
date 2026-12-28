/* SPDX-License-Identifier: MIT */
/* Streaming core of a 1216 x 684 parallel e-paper panel.
 *
 * The LCD controller reads one byte per pixel from the state buffer in every
 * scan frame and turns it into a two-bit drive code through a 256-entry lookup
 * table. The byte holds the frame at which the pixel's drive ends, so the CPU
 * changes the lookup table once per frame and a pixel's byte once per
 * transition:
 *
 *     0..104   to black, E mod 105
 *   105..209   to white, 105 + E mod 105
 *   210..237   gray convergence: 210 + 14 * (left the white rail) + gray - 1
 *   240..255   at rest at gray 0 (black) .. 15 (white)
 *
 * T, the ring time, is the number of the last normal frame that started. A
 * failed frame is repeated and a stalled frame drives nothing; T stays.
 *
 * Coordinates are the panel's own: x runs along the source lines, 0..1215, y
 * is the gate row, 0..683. Pixels are written in blocks of 32 columns and up
 * to 32 rows; block rows start at y = -20, so that the last one ends at the
 * last gate row and the first one holds 12 rows.
 *
 * Threads: one thread writes (epd_stream_write, the convergence calls), one
 * retires, the frame interrupt calls epd_stream_frame_done. epd_stream_port.h
 * supplies the lock between the two threads and the interrupt mask. */
#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define EPD_WIDTH 1216u
#define EPD_HEIGHT 684u
#define EPD_PIXELS (EPD_WIDTH * EPD_HEIGHT)
#define EPD_BLOCK 32u
#define EPD_BLOCK_COLUMNS (EPD_WIDTH / EPD_BLOCK)
#define EPD_ROW_BIAS 20u
#define EPD_BLOCK_ROWS ((EPD_HEIGHT + EPD_ROW_BIAS) / EPD_BLOCK)
#define EPD_BLOCKS (EPD_BLOCK_COLUMNS * EPD_BLOCK_ROWS)

#define EPD_RING 105u
#define EPD_TAG_WHITE EPD_RING
#define EPD_CONVERGE 210u
#define EPD_CONVERGE_LEVELS 14u
#define EPD_CONVERGE_CODES (2u * EPD_CONVERGE_LEVELS)
#define EPD_REST 240u
#define EPD_REST_BLACK 240u
#define EPD_REST_WHITE 255u

#define EPD_CODE_HOLD 0u
#define EPD_CODE_BLACK 1u
#define EPD_CODE_WHITE 2u
#define EPD_LUT_ENTRY(code) (0xff000000u | (code))

/* Frames of the two transitions. A drive from the black rail to white starts
 * with `pre` black frames. `delay_max` bounds the start delay a writer uses. */
typedef struct {
  uint8_t black, white, pre, delay_max;
} epd_stream_wave;

typedef enum {
  EPD_FRAME_STOP,   /* Every drive has ended: do not start another frame. */
  EPD_FRAME_NEXT,   /* T advanced and the lookup table changed. */
  EPD_FRAME_REPEAT, /* The frame failed: scan it again, same table. */
  EPD_FRAME_STALL,  /* Scan a frame that drives nothing. */
} epd_frame_action;

typedef struct {
  uint32_t frames, repeats, stalls;
  uint32_t blocks, late; /* blocks written, and writes whose frame had begun */
  uint32_t retired;
  uint32_t batches; /* convergence batches */
  uint64_t changed; /* pixels sent to a rail */
} epd_stream_stats;

/* Results of epd_stream_write. */
#define EPD_WROTE 1u        /* at least one pixel changed its drive */
#define EPD_WANTS_GRAY 2u   /* a pixel is not at its gray level */
#define EPD_CONVERGING 4u   /* a pixel took a convergence code */
#define EPD_PENDING_WHITE 8u /* some black pixels await confirmation before erasure */

/* `state` holds EPD_PIXELS bytes the LCD controller reads, `target` one bit
 * per pixel (1 is white) in EPD_HEIGHT * EPD_BLOCK_COLUMNS words. Every pixel
 * starts at rest at `gray`. */
void epd_stream_init(const epd_stream_wave *wave, uint8_t *state, uint32_t *target,
                     uint8_t gray);

/* First gate row and row count of a block row. */
static inline unsigned epd_block_first_row(unsigned block_row) {
  return block_row == 0u ? 0u : block_row * EPD_BLOCK - EPD_ROW_BIAS;
}
static inline unsigned epd_block_row_count(unsigned block_row) {
  return block_row == 0u ? EPD_BLOCK - EPD_ROW_BIAS : EPD_BLOCK;
}

/* Send a block's pixels toward the rails `fast` names: one word per row, bit i
 * is column 32 * block_column + i, 1 is white. `gray` holds the 16-level gray
 * of the same pixels, 32 bytes per row. A pixel on a rail or on its way to one
 * is written when its bit differs from the target; a pixel at rest in between
 * or in convergence when its gray differs. `converge` also gives convergence
 * codes to pixels at rest on a rail that is not their gray; it needs an open
 * batch. The drive starts `delay` frames after the next frame.
 * Returns EPD_WROTE | EPD_WANTS_GRAY | EPD_CONVERGING. */
unsigned epd_stream_write(unsigned block_column, unsigned block_row, const uint32_t *fast,
                          const uint8_t *gray, bool converge, unsigned delay);

/* As above, but defer erasing the previous drawing's black area bits in
 * `keep` (one word per row). Gray and convergence bypass the wait. If the
 * result includes EPD_PENDING_WHITE, submit the next drawing or confirm the
 * unchanged block's white bits with epd_stream_send at the next presentation.
 * For lighter scrolling text pass the moving block's area mask in `scroll_area`.
 * Only new black bits outside the mask are eligible. NULL keeps normal timing. */
unsigned epd_stream_write_pending(unsigned block_column, unsigned block_row, const uint32_t *fast,
                                  const uint8_t *gray, bool converge, unsigned delay,
                                  const uint32_t *keep, const uint32_t *scroll_area);

/* An idle panel starts after the last block of a presentation. */
void epd_stream_update_begin(void);
void epd_stream_update_end(void);

/* May the block hold gray levels or codes? Without convergence, passing NULL
 * for `gray` requests rails only, replacing any old grays with the fast bits.
 * The caller tracks which blocks need their gray levels restored later. */
bool epd_stream_has_gray(unsigned block_column, unsigned block_row);

/* Send only the pixels of `change`, in the format of `fast`, to the rails `fast`
 * names. Only bits differing from their targets are written. Those pixels
 * may not rest between the rails or converge. */
void epd_stream_send(unsigned block_column, unsigned block_row, const uint32_t *change,
                     const uint32_t *fast);

/* True while a block holds a tag that is not retired yet. */
bool epd_stream_block_busy(unsigned block_column, unsigned block_row);
/* No tag, no convergence and no scan. */
bool epd_stream_quiet(void);

/* Return ended tags to their rail's rest value, at most `budget` blocks, and
 * finish an ended convergence batch. Returns true while blocks remain. Call
 * once per frame from a thread above the writer. */
bool epd_stream_retire(unsigned budget);

/* Convergence: open a batch, write its blocks with `converge`, then run it.
 * `drive[frame][code]` is the drive code of convergence code 210 + code; it
 * stays readable until the batch ends. Opening fails while a batch exists.
 * Running a batch without pixels closes it. */
bool epd_stream_converge_open(void);
void epd_stream_converge_run(const uint8_t (*drive)[EPD_CONVERGE_CODES], uint32_t frames);
bool epd_stream_converge_idle(void);

/* Frame interrupt. `ok` is false when the panel may not have received the
 * frame. The caller copies epd_stream_lut() to the controller before it starts
 * the next frame. */
epd_frame_action epd_stream_frame_done(bool ok);
/* Begin scanning: advances T and builds the table of the first frame. False
 * when nothing is due or a scan runs. */
bool epd_stream_begin(void);
/* A scan stopped without completing its frame, after a hardware fault: T
 * stays and epd_stream_begin repeats the frame. */
void epd_stream_abort(void);
const uint32_t *epd_stream_lut(void);

/* Whole-panel waveforms (initialization, full refresh) use the controller's
 * pair format: old gray in the high nibble, new gray in the low nibble. Both
 * calls need epd_stream_quiet(). `to_pairs` keeps every pixel's gray. */
void epd_stream_to_pairs(void);
void epd_stream_from_pairs(void);

void epd_stream_stats_get(epd_stream_stats *out);
uint32_t epd_stream_time(void);
