/* ==========================================================================
   fonts.c - font registry
   ========================================================================== */
#include "fonts.h"
#include "glyphs.h"

extern const lv_font_t nupetscii_mono8, cp437_mono8;
extern const lv_font_t nupetscii_olivetti_thin, cp437_olivetti_thin;

static const struct { uint8_t id; const char *name; const lv_font_t *font; } table[] = {
  { FONT_NUPETSCII_MONO8,    "Mono8-NupetSCII",       &nupetscii_mono8 },
  { FONT_CP437_MONO8,        "Mono8-CP437",           &cp437_mono8 },
  { FONT_NUPETSCII_OLIVETTI, "OlivettiThin-NupetSCII", &nupetscii_olivetti_thin },
  { FONT_CP437_OLIVETTI,     "OlivettiThin-CP437",    &cp437_olivetti_thin },
};
#define N_FONTS (sizeof(table) / sizeof(table[0]))

static int find( uint8_t id ){
  for( unsigned i=0; i<N_FONTS; i++ ) if( table[i].id == id ) return (int)i;
  return -1;
}

bool font_is_graphic_id( uint8_t id ){ return find( id ) >= 0; }

const char *font_name( uint8_t id ){
  if( id == FONT_ASCII ) return "ASCII";
  int i = find( id );
  return i < 0 ? "?" : table[i].name;
}

void fonts_select( uint8_t font_id, uint8_t graph_id ){
  int i = find( font_id == FONT_ASCII ? graph_id : font_id );
  if( i < 0 ) i = 0;
  glyphs_build( table[i].font, font_id == FONT_ASCII );
}
