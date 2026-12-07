/* ==========================================================================
   charset.h - received character -> glyph index

   designator = character set invoked in GL (G0/G1 designated by ESC ( / ESC ) ):
     'B' US ASCII, 'A' UK (treated as ASCII), '0' DEC Special Graphics,
     '2' double line drawing (extension)
   ========================================================================== */
#ifndef CHARSET_H
#define CHARSET_H

#include <stdint.h>
#include <stdbool.h>

/* *inverse is set when the glyph must be shown in inverse video
   (ASCII font: characters 0x80..0xFF, CP/M convention) */
uint8_t charset_map( uint8_t ch, uint8_t designator, uint8_t font_id, bool *inverse );

#endif
