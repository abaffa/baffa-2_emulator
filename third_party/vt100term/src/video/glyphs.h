/* ==========================================================================
   glyphs.h - 256 glyphs table built from a bitmap font

   Glyph index layout (the 'glyph' byte of a cell):
     0x00..0x1F  DEC Special Graphics, drawn by code (chars 0x5F..0x7E)
     0x20..0x7E  printable ASCII of the font
     0x7F        graphic font: font glyph (CP437 house)  / ASCII mode: full block
     0x80..0xFF  graphic font: NupetSCII or CP437 upper half
                 ASCII mode : 0x80..0x8A double line box drawing (j..x),
                              0xA0..0xFF inverse video of 0x20..0x7F
   ========================================================================== */
#ifndef GLYPHS_H
#define GLYPHS_H

#include <stdint.h>
#include <stdbool.h>
#include "../../fonts/font.h"

#define GLYPH_DEC_FIRST   0x00   /* DEC special graphics 0x5F..0x7E */
#define GLYPH_FULL_BLOCK  0x7F   /* ASCII mode only */
#define GLYPH_DBL_FIRST   0x80   /* ASCII mode only: double lines 'j'..'x' */

void    glyphs_init(void);                                  /* expansion table */
void    glyphs_build( const lv_font_t *font, bool ascii_mode );
uint8_t glyphs_row( uint8_t glyph, int row );               /* tests / tools  */

#endif
