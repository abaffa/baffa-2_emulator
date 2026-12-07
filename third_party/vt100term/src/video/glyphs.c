/* ==========================================================================
   glyphs.c - glyph table: LVGL 4 bpp fonts converted to 1 bpp rows,
              DEC line drawing glyphs drawn from a segment description
   ========================================================================== */
#include <string.h>
#include "glyphs.h"
#include "video_tables.h"

uint8_t  glyph_rows[GLYPH_H][256] __attribute__((aligned(4)));
uint32_t expand_tab[256][4]       __attribute__((aligned(16)));
uint8_t  underline_row = GLYPH_H - 3;
uint8_t  strike_row    = GLYPH_H / 2;

typedef uint8_t glyph_t[GLYPH_H];

/* ------------------------------------------------------------------------
   Drawing primitives
   ------------------------------------------------------------------------ */
static void px( glyph_t g, int x, int y ){
  if( x >= 0 && x < GLYPH_W && y >= 0 && y < GLYPH_H ) g[y] |= (uint8_t)(0x80u >> x);
}

/* segment program: opcodes followed by their arguments, END terminated */
enum { END, H, V, D, P, M };
/*  H x0 x1 y   horizontal line          V x y0 y1   vertical line
    D x y dx n  diagonal (n pixels, dy=+1, dx=+1/-1)
    P x y       single pixel             M letter x y  3x5 mini letter   */

static const uint16_t mini_font[8] = {          /* 3x5, MSB first, row major */
  0x5BED /*H*/, 0x7492 /*T*/, 0x79A4 /*F*/, 0x3923 /*C*/,
  0x6BAD /*R*/, 0x4927 /*L*/, 0x5FFD /*N*/, 0x5B6A /*V*/ };
enum { MH, MT, MF, MC, MR, ML, MN, MV };

static void run( glyph_t g, const uint8_t *p ){
  memset( g, 0, GLYPH_H );
  while( *p != END ){
    switch( *p ){
      case H: for( int x=p[1]; x<=p[2]; x++ ) px( g, x, p[3] ); p += 4; break;
      case V: for( int y=p[2]; y<=p[3]; y++ ) px( g, p[1], y ); p += 4; break;
      case D: for( int i=0; i<p[4]; i++ ) px( g, p[1] + (p[3] ? -i : i), p[2] + i ); p += 5; break;
      case P: px( g, p[1], p[2] ); p += 3; break;
      case M:
        for( int i=0; i<15; i++ )
          if( mini_font[p[1]] & (0x4000u >> i) ) px( g, p[2] + i % 3, p[3] + i / 3 );
        p += 4; break;
      default: return;
    }
  }
}

#define B (GLYPH_H-1)
/* DEC Special Graphics 0x5F..0x7E, single lines through x=3 / y=7 */
static const uint8_t dec_prog[32][32] = {
  /* _ blank        */ { END },
  /* ` diamond      */ { H,3,3,4, H,2,4,5, H,1,5,6, H,0,6,7, H,1,5,8, H,2,4,9, H,3,3,10, END },
  /* a checkerboard */ { END },  /* special case, see below */
  /* b HT           */ { M,MH,0,2, M,MT,4,8, END },
  /* c FF           */ { M,MF,0,2, M,MF,4,8, END },
  /* d CR           */ { M,MC,0,2, M,MR,4,8, END },
  /* e LF           */ { M,ML,0,2, M,MF,4,8, END },
  /* f degree       */ { H,2,4,2, V,1,3,4, V,5,3,4, H,2,4,5, END },
  /* g plus/minus   */ { V,3,3,9, H,0,6,6, H,0,6,11, END },
  /* h NL           */ { M,MN,0,2, M,ML,4,8, END },
  /* i VT           */ { M,MV,0,2, M,MT,4,8, END },
  /* j ┘ */ { H,0,3,7, V,3,0,7, END },
  /* k ┐ */ { H,0,3,7, V,3,7,B, END },
  /* l ┌ */ { H,3,7,7, V,3,7,B, END },
  /* m └ */ { H,3,7,7, V,3,0,7, END },
  /* n ┼ */ { H,0,7,7, V,3,0,B, END },
  /* o scan 1 */ { H,0,7,1, END },
  /* p scan 3 */ { H,0,7,4, END },
  /* q ─      */ { H,0,7,7, END },
  /* r scan 7 */ { H,0,7,10, END },
  /* s scan 9 */ { H,0,7,13, END },
  /* t ├ */ { V,3,0,B, H,3,7,7, END },
  /* u ┤ */ { V,3,0,B, H,0,3,7, END },
  /* v ┴ */ { H,0,7,7, V,3,0,7, END },
  /* w ┬ */ { H,0,7,7, V,3,7,B, END },
  /* x │ */ { V,3,0,B, END },
  /* y ≤ */ { D,5,3,1,4, D,2,6,0,4, H,1,6,11, END },
  /* z ≥ */ { D,1,3,0,4, D,4,6,1,4, H,1,6,11, END },
  /* { π */ { H,0,6,5, V,1,6,11, V,5,6,11, END },
  /* | ≠ */ { H,0,6,6, H,0,6,9, D,5,4,1,3, D,3,7,1,2, D,1,9,1,3, END },
  /* } £ */ { H,3,5,3, V,2,4,10, H,1,4,7, H,1,6,11, P,6,4, END },
  /* ~ · */ { H,3,4,7, H,3,4,8, END },
};

/* double lines (extension ESC ( 2), in the order j k l m n q t u v w x */
static const uint8_t dbl_prog[11][36] = {
  /* j ╝ */ { H,0,4,8, V,4,0,8, H,0,2,6, V,2,0,6, END },
  /* k ╗ */ { H,0,4,6, V,4,6,B, H,0,2,8, V,2,8,B, END },
  /* l ╔ */ { H,2,7,6, V,2,6,B, H,4,7,8, V,4,8,B, END },
  /* m ╚ */ { H,2,7,8, V,2,0,8, H,4,7,6, V,4,0,6, END },
  /* n ╬ */ { H,0,2,6, V,2,0,6, H,4,7,6, V,4,0,6, H,0,2,8, V,2,8,B, H,4,7,8, V,4,8,B, END },
  /* q ═ */ { H,0,7,6, H,0,7,8, END },
  /* t ╠ */ { V,2,0,B, V,4,0,6, H,4,7,6, V,4,8,B, H,4,7,8, END },
  /* u ╣ */ { V,4,0,B, V,2,0,6, H,0,2,6, V,2,8,B, H,0,2,8, END },
  /* v ╩ */ { H,0,7,8, V,2,0,6, H,0,2,6, V,4,0,6, H,4,7,6, END },
  /* w ╦ */ { H,0,7,6, V,2,8,B, H,0,2,8, V,4,8,B, H,4,7,8, END },
  /* x ║ */ { V,2,0,B, V,4,0,B, END },
};
#undef B

/* ------------------------------------------------------------------------
   LVGL font extraction
   ------------------------------------------------------------------------ */
static void font_glyph( const lv_font_t *f, int code, glyph_t g, int top ){
  memset( g, 0, GLYPH_H );
  const lv_font_fmt_txt_cmap_t *cm = f->dsc->cmaps;
  int idx = code - cm->range_start;
  if( idx < 0 || idx >= cm->range_length ) return;
  const lv_font_fmt_txt_glyph_dsc_t *d = &f->dsc->glyph_dsc[ idx + cm->glyph_id_start ];
  const uint8_t *bmp = f->dsc->glyph_bitmap + d->bitmap_index;
  int lh = f->line_height, bi = 0;
  for( int y=0; y<lh; y++ ){
    int ey = y - lh + f->base_line + d->ofs_y + d->box_h;   /* row inside the box */
    if( ey < 0 || ey >= d->box_h ) continue;
    for( int ex=0; ex<d->box_w; ex++, bi++ ){
      uint8_t v = (bi & 1) ? (bmp[bi >> 1] & 0x0F) : (bmp[bi >> 1] >> 4);
      if( v >= 8 ) px( g, ex + d->ofs_x, y + top );        /* 4 bpp -> 1 bpp */
    }
  }
}

/* ------------------------------------------------------------------------
   Public
   ------------------------------------------------------------------------ */
void glyphs_init(void){
  for( int b=0; b<256; b++ )
    for( int w=0; w<4; w++ )
      expand_tab[b][w] = ((b & (0x80 >> (2*w))) ? 0x0000FFFFu : 0) |   /* left pixel  */
                         ((b & (0x40 >> (2*w))) ? 0xFFFF0000u : 0);    /* right pixel */
}

void glyphs_build( const lv_font_t *font, bool ascii_mode ){
  static glyph_t g[256];
  int lh  = font->line_height;
  int top = (GLYPH_H - lh) / 2;
  if( top < 0 ) top = 0;

  for( int i=0; i<32; i++ ){
    if( i == 'a' - 0x5F ){                       /* checkerboard */
      for( int y=0; y<GLYPH_H; y++ ) g[i][y] = (y & 1) ? 0x55 : 0xAA;
    } else
      run( g[i], dec_prog[i] );
  }
  for( int c=0x20; c<0x80; c++ ) font_glyph( font, c, g[c], top );

  if( ascii_mode ){
    memset( g[GLYPH_FULL_BLOCK], 0xFF, GLYPH_H );
    for( int c=0x80; c<0xA0; c++ ) memset( g[c], 0, GLYPH_H );
    for( int i=0; i<11; i++ ) run( g[GLYPH_DBL_FIRST + i], dbl_prog[i] );
    for( int c=0xA0; c<0x100; c++ )
      for( int y=0; y<GLYPH_H; y++ ) g[c][y] = (uint8_t)~g[c - 0x80][y];
  } else {
    for( int c=0x80; c<0x100; c++ ) font_glyph( font, c, g[c], top );
  }

  int ul = top + lh - font->base_line + 1;
  underline_row = (uint8_t)(ul < GLYPH_H ? ul : GLYPH_H - 1);
  strike_row    = (uint8_t)(top + (lh - font->base_line) / 2 + 2);

  for( int y=0; y<GLYPH_H; y++ )                 /* transpose to row major */
    for( int c=0; c<256; c++ ) glyph_rows[y][c] = g[c][y];
}

uint8_t glyphs_row( uint8_t glyph, int row ){ return glyph_rows[row][glyph]; }
