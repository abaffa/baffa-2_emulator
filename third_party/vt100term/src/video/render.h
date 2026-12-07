/* ==========================================================================
   render.h - scanline renderer: cells -> pixels

   video_state is written by the terminal (core 0) and read by the
   renderer (core 1). Every field is a single aligned load/store.
   ========================================================================== */
#ifndef RENDER_H
#define RENDER_H

#include <stdint.h>
#include <stdbool.h>
#include "../term/cell.h"

enum { CURSOR_BLOCK, CURSOR_UNDERLINE, CURSOR_BAR };

typedef struct {
  row_t * volatile *rows;     /* TERM_ROWS row pointers of the visible screen */
  volatile int16_t  cx, cy;   /* cursor position                              */
  volatile bool     cursor_on;/* cursor drawn in this frame                   */
  volatile uint8_t  cursor_shape;
  volatile bool     blink_on; /* phase of blinking text (true = visible)      */
  volatile bool     reverse;  /* DECSCNM: whole screen in reverse video       */
  volatile bool     gfx_off;  /* local menus: every row in text mode          */
} video_state_t;

extern video_state_t video_state;

/* Render scanline y (0..SCREEN_H-1) as SCREEN_W/2 words, 2 pixels per word
   (low half-word = left pixel). */
void render_line( uint32_t *out, int y );

#endif
