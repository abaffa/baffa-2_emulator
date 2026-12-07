/* ==========================================================================
   fonts.h - available font faces / charsets

   Font id = font face (high nibble) + charset (low nibble), stored as-is in
   the flash configuration.
   ========================================================================== */
#ifndef FONTS_H
#define FONTS_H

#include <stdint.h>
#include <stdbool.h>
#include "../../fonts/font.h"

#define CHARSET_NUPETSCII   0x01
#define CHARSET_CP437       0x02
#define FACE_MONO8          0x00
#define FACE_OLIVETTI_THIN  0x10

#define FONT_ASCII                   0x00   /* 7 bits, 8th bit = inverse video */
#define FONT_NUPETSCII_MONO8         (FACE_MONO8 | CHARSET_NUPETSCII)
#define FONT_CP437_MONO8             (FACE_MONO8 | CHARSET_CP437)
#define FONT_NUPETSCII_OLIVETTI      (FACE_OLIVETTI_THIN | CHARSET_NUPETSCII)
#define FONT_CP437_OLIVETTI          (FACE_OLIVETTI_THIN | CHARSET_CP437)

static inline uint8_t font_charset( uint8_t id ){ return id & 0x0F; }
bool        font_is_graphic_id( uint8_t id );          /* one of the 4 graphic fonts */
const char *font_name( uint8_t id );
/* rebuild the glyph table: font_id = FONT_ASCII or a graphic font,
   graph_id = graphic font whose face is used in ASCII mode */
void        fonts_select( uint8_t font_id, uint8_t graph_id );

#endif
