/* ==========================================================================
   charset.c - received character -> glyph index
   ========================================================================== */
#include "charset.h"
#include "../video/fonts.h"
#include "../video/glyphs.h"

/* box drawing characters of the DEC set, in this order */
static const char box_chars[] = "jklmnqtuvwx";
/*                                  ┘    ┐    ┌    └    ┼    ─    ├    ┤    ┴    ┬    │  */
static const uint8_t nupet_single[11] = { 0xBD,0xAE,0xB0,0xAD,0xDB,0xC3,0xAB,0xB3,0xB1,0xB2,0xDD };
static const uint8_t nupet_double[11] = { 0xE7,0xE4,0xE2,0xE5,0xEA,0xE1,0xE8,0xE9,0xE6,0xE3,0xE0 };
static const uint8_t cp437_single[11] = { 0xD9,0xBF,0xDA,0xC0,0xC5,0xC4,0xC3,0xB4,0xC1,0xC2,0xB3 };
static const uint8_t cp437_double[11] = { 0xBC,0xBB,0xC9,0xC8,0xCE,0xCD,0xCC,0xB9,0xCA,0xCB,0xBA };

static int box_index( uint8_t ch ){
  for( int i=0; box_chars[i]; i++ ) if( (uint8_t)box_chars[i] == ch ) return i;
  return -1;
}

uint8_t charset_map( uint8_t ch, uint8_t designator, uint8_t font_id, bool *inverse ){
  const bool ascii = (font_id == FONT_ASCII);
  *inverse = false;

  if( ch >= 0x80 ){
    if( !ascii ) return ch;              /* NupetSCII / CP437 upper half   */
    *inverse = true;                     /* ASCII: 8th bit = inverse video */
    ch &= 0x7F;
    return ch < 0x20 ? ' ' : ch;
  }

  int box = box_index( ch );
  if( designator == '0' && ch >= 0x5F && ch <= 0x7E ){
    if( box >= 0 && !ascii )             /* use the line glyphs of the font */
      return font_charset( font_id ) == CHARSET_CP437 ? cp437_single[box] : nupet_single[box];
    return (uint8_t)(GLYPH_DEC_FIRST + (ch - 0x5F));
  }
  if( designator == '2' && box >= 0 ){
    if( ascii ) return (uint8_t)(GLYPH_DBL_FIRST + box);
    return font_charset( font_id ) == CHARSET_CP437 ? cp437_double[box] : nupet_double[box];
  }
  return ch;
}
