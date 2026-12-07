/* ==========================================================================
   cell.h - screen geometry and character cell format

   A cell is one 32 bit word:
        bits  0..7   glyph index (0..255, see glyphs.h for the table layout)
        bits  8..15  foreground colour (xterm 256 colours index)
        bits 16..23  background colour
        bits 24..31  CELL_xxx flags drawn by the renderer

   Inverse video and conceal are resolved when a character is written
   (colours swapped / blank glyph), so the renderer only knows the three
   decorations below. Cells without flags take the fast assembly path.
   ========================================================================== */
#ifndef CELL_H
#define CELL_H

#include <stdint.h>
#include <stdbool.h>
#if defined(_MSC_VER) && !defined(__clang__) && !defined(__attribute__)
#define __attribute__(x)          /* MSVC: GCC attributes (packing, alignment, inline) not needed on a PC */
#endif

#define TERM_COLS     80
#define TERM_ROWS     30
#define GLYPH_W        8
#define GLYPH_H       16                       /* 30 x 16 = 480 scanlines */
#define SCREEN_W      (TERM_COLS * GLYPH_W)
#define SCREEN_H      (TERM_ROWS * GLYPH_H)

typedef uint32_t cell_t;

#define CELL(gl, fg, bg, fl) ( (uint32_t)(uint8_t)(gl)        | ((uint32_t)(uint8_t)(fg) << 8) | \
                               ((uint32_t)(uint8_t)(bg) << 16) | ((uint32_t)(uint8_t)(fl) << 24) )
#define CELL_GLYPH(c) ((uint8_t)(c))
#define CELL_FG(c)    ((uint8_t)((c) >> 8))
#define CELL_BG(c)    ((uint8_t)((c) >> 16))
#define CELL_FLAGS(c) ((uint8_t)((c) >> 24))

/* decorations drawn by the renderer (must stay < 8, see render_m0plus.S) */
#define CELL_UNDERLINE 0x01
#define CELL_BLINK     0x02
#define CELL_STRIKE    0x04
#define CELL_FLAGS_MASK 0x07

#define COLOR_DEFAULT_FG 7
#define COLOR_DEFAULT_BG 0

typedef struct { cell_t c[TERM_COLS]; } row_t;

#endif
