/* ==========================================================================
   video_tables.h - lookup tables shared by glyphs.c, palette.c, render.c
   (internal to the video module)
   ========================================================================== */
#ifndef VIDEO_TABLES_H
#define VIDEO_TABLES_H

#if defined(_MSC_VER) && !defined(__clang__) && !defined(__attribute__)
#define __attribute__(x)          /* MSVC: GCC attributes (packing, alignment, inline) not needed on a PC */
#endif
#include <stdint.h>
#include "../term/cell.h"

/* glyph pixels, row major: glyph_rows[row][glyph], 1 bit/pixel, MSB = left */
extern uint8_t  glyph_rows[GLYPH_H][256];
/* byte -> 4 words of 2-pixel masks (0xFFFF where the pixel is foreground) */
extern uint32_t expand_tab[256][4];
/* palette: one pixel (pal16) and the same pixel doubled in a word (pal32) */
extern uint16_t pal16[256];
extern uint32_t pal32[256];
/* glyph rows used by the underline / strike-through decorations */
extern uint8_t  underline_row, strike_row;

#ifdef VT_TARGET
#include "pico.h"                 /* __not_in_flash_func */
#else
#define __not_in_flash_func(f) f
#endif

#endif
