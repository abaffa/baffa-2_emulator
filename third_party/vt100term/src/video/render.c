/* ==========================================================================
   render.c - scanline renderer

   For each cell, 8 pixels = 4 words:  word = bg2 ^ (fx2 & expand_tab[bits][i])
   with bg2 = background pixel doubled, fx2 = (foreground ^ background) doubled.

   On the RP2040 the loop over the cells is render_m0plus.S (assembly, ~33
   cycles per cell). render_cells_c() is the portable version used by the host
   test-suite and for the rarely used DECSCNM reverse screen mode.
   ========================================================================== */
#ifdef VT_TARGET
#include "pico.h"
#endif
#include "render.h"
#include "video_tables.h"
#include "../gfx/gfx.h"

video_state_t video_state;

static inline __attribute__((always_inline))
void emit( uint32_t *o, uint32_t bits, uint32_t bg2, uint32_t fx2 ){
  if( !bits ){
    o[0] = o[1] = o[2] = o[3] = bg2;
  } else {
    const uint32_t *m = expand_tab[bits];
    o[0] = bg2 ^ (fx2 & m[0]);
    o[1] = bg2 ^ (fx2 & m[1]);
    o[2] = bg2 ^ (fx2 & m[2]);
    o[3] = bg2 ^ (fx2 & m[3]);
  }
}

/* glyph bits of a cell on glyph row gl (pixels in grow), with its decorations */
static inline __attribute__((always_inline))
uint32_t cell_bits( cell_t c, const uint8_t *grow, int gl ){
  uint32_t fl = CELL_FLAGS(c), bits = grow[CELL_GLYPH(c)];
  if( fl ){
    if( (fl & CELL_BLINK) && !video_state.blink_on ) bits = 0;
    if( ((fl & CELL_UNDERLINE) && gl == underline_row) ||
        ((fl & CELL_STRIKE)    && gl == strike_row) ) bits = 0xFF;
  }
  return bits;
}

static void __not_in_flash_func(render_cursor)( uint32_t *o, cell_t c, const uint8_t *grow, int gl ){
  uint32_t bits = cell_bits( c, grow, gl );
  uint32_t fg = CELL_FG(c), bg = CELL_BG(c);
  bool inv = video_state.reverse;
  switch( video_state.cursor_shape ){
    case CURSOR_UNDERLINE: if( gl >= GLYPH_H - 2 ) bits = 0xFF; break;
    case CURSOR_BAR:       bits |= 0xC0; break;
    default:               inv = !inv; break;
  }
  if( inv ){ uint32_t t = fg; fg = bg; bg = t; }
  emit( o, bits, pal32[bg], pal32[fg] ^ pal32[bg] );
}

static void __not_in_flash_func(render_cells_c)( uint32_t *o, const cell_t *cells, int n, const uint8_t *grow, int gl ){
  const bool rev = video_state.reverse;
  uint32_t last = 0xFFFFFFFFu, bg2 = 0, fx2 = 0;
  for( int x=0; x<n; x++, o += 4 ){
    cell_t c = cells[x];
    if( (c >> 8) != last ){                 /* colours of a new run */
      last = c >> 8;
      uint32_t fg = CELL_FG(c), bg = CELL_BG(c);
      if( rev ){ uint32_t t = fg; fg = bg; bg = t; }
      bg2 = pal32[bg];
      fx2 = pal32[fg] ^ bg2;
    }
    emit( o, cell_bits( c, grow, gl ), bg2, fx2 );
  }
}

#ifdef VT_ASM_RENDER
typedef struct {
  uint32_t bg2, fx2, last_key;
  const uint32_t *pal32;
  const uint32_t *expand;
  const uint8_t  *glyph_row;
  uint32_t deco[8];       /* per flags value: and_mask | or_mask << 8 */
} render_ctx_t;
void render_cells_m0( uint32_t *out, const cell_t *cells, const cell_t *end, render_ctx_t *ctx );
#endif

/* (core 1 code: no memcpy for the little copies, the SDK keeps it in flash) */
#if defined(__GNUC__) && !defined(__clang__)
#define NO_LIBCALLS __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define NO_LIBCALLS
#endif

#ifdef VT_ASM_RENDER
typedef render_ctx_t *ctxp_t;
#else
typedef void *ctxp_t;
#endif

/* n cells of a run, through the assembly loop when it can be used */
static inline __attribute__((always_inline))
void cells_out( uint32_t *o, const cell_t *c, int n, const uint8_t *grow, int gl, ctxp_t ctx ){
#ifdef VT_ASM_RENDER
  if( ctx ){ ctx->glyph_row = grow; render_cells_m0( o, c, c + n, ctx ); return; }
#endif
  render_cells_c( o, c, n, grow, gl );
}

/* bitmap cells c0 .. c0+n-1 of bitmap line by */
static inline __attribute__((always_inline))
void bitmap_cells( uint32_t *o, int c0, int n, int by, int gl, ctxp_t ctx ){
  cells_out( o, gfx_attr[by / GFX_ATTR_H] + c0, n, gfx_bitmap[by], gl, ctx );
}

/* Scanline y is selected by the display mode of its row (gfx.h):
   text rows read the font, tile rows a tile bank, bitmap rows use the
   bitmap line as "glyph row" and attribute cells whose glyph = column. */
void NO_LIBCALLS __not_in_flash_func(render_line)( uint32_t *out, int y ){
  const int row = y / GLYPH_H, gl = y % GLYPH_H;
  const uint8_t mode = video_state.gfx_off ? GFX_ROW_TEXT : gfx_row_mode[row];
  const cell_t  *cells = 0;
  const uint8_t *grow = 0;
  bool text = true;
  int by = 0;
  if( mode == GFX_ROW_BITMAP ){
    by = y + gfx_scroll;
    if( by >= GFX_H ) by -= GFX_H;
    text = false;
  } else {
    cells = video_state.rows[row]->c;
    grow  = (mode >= GFX_ROW_TILES0) ? gfx_tiles[mode - GFX_ROW_TILES0][gl] : glyph_rows[gl];
  }

  ctxp_t cp = 0;
#ifdef VT_ASM_RENDER
  render_ctx_t ctx;
  if( !video_state.reverse ){
    ctx.bg2 = ctx.fx2 = 0;
    ctx.last_key = 0xFFFFFFFFu;
    ctx.pal32 = pal32;
    ctx.expand = &expand_tab[0][0];
    ctx.glyph_row = grow;
    const bool ul = gl == underline_row, st = gl == strike_row, off = !video_state.blink_on;
    for( uint32_t f=0; f<8; f++ ){
      uint32_t and_m = ((f & CELL_BLINK) && off) ? 0x00 : 0xFF;
      uint32_t or_m  = (((f & CELL_UNDERLINE) && ul) || ((f & CELL_STRIKE) && st)) ? 0xFF : 0x00;
      ctx.deco[f] = and_m | (or_m << 8);
    }
    cp = &ctx;
  }
#endif
  if( text ){
    cells_out( out, cells, TERM_COLS, grow, gl, cp );
  } else if( gfx_ncband ){
    /* column bands (version 6): each band's cells from its own bitmap
       line, the others from by; no sideways scroll meanwhile */
    const int nb = gfx_ncband;
    int c = 0;
    for( int i=0; i<nb; i++ ){
      const gfx_cband_t b = gfx_cband[i];
      if( b.c0 < c ) continue;                          /* (overlaps) */
      if( b.c0 > c ) bitmap_cells( out + 4 * c, c, b.c0 - c, by, gl, cp );
      int by2 = by + b.v;
      if( by2 >= GFX_H ) by2 -= GFX_H;
      bitmap_cells( out + 4 * b.c0, b.c0, b.n, by2, gl, cp );
      c = b.c0 + b.n;
    }
    if( c < TERM_COLS ) bitmap_cells( out + 4 * c, c, TERM_COLS - c, by, gl, cp );
    if( gfx_hflags & GFX_H_MASK )  out[0] = out[1] = out[2] = out[3] = 0;
    if( gfx_hflags & GFX_H_MASKR ) out[316] = out[317] = out[318] = out[319] = 0;
  } else {
    /* horizontal scroll (version 5): screen x 0 shows bitmap x hs, the
       bitmap wraps around; hs = the scroll + this line's own (GFX_H_LINES).
       A cell is 4 words of 2 pixels; hs is even, so the fine part f is 0 - 3
       words. The cell cut at the left edge goes through a small buffer: its
       last 4 - f words start the line and its first f words end it (the
       bitmap is 640 wide, so it is the same cell). */
    const uint8_t hf = gfx_hflags;
    int hs = gfx_hscroll;
    if( hf & GFX_H_LINES ){
      hs += gfx_hline[y];
      if( hs >= GFX_W ) hs -= GFX_W;
    }
    const int cb = hs >> 3, f = (hs & 7) >> 1;
    if( !f ){
      bitmap_cells( out, cb, TERM_COLS - cb, by, gl, cp );
      if( cb ) bitmap_cells( out + 4 * (TERM_COLS - cb), 0, cb, by, gl, cp );
    } else {
      uint32_t t[4];
      bitmap_cells( t, cb, 1, by, gl, cp );
      uint32_t *o = out;
      for( int k=f; k<4; k++ ) *o++ = t[k];
      if( cb + 1 < TERM_COLS ){ bitmap_cells( o, cb + 1, TERM_COLS - cb - 1, by, gl, cp ); o += 4 * (TERM_COLS - cb - 1); }
      if( cb ){ bitmap_cells( o, 0, cb, by, gl, cp ); o += 4 * cb; }
      for( int k=0; k<f; k++ ) *o++ = t[k];
    }
    if( hf & GFX_H_MASK )  out[0] = out[1] = out[2] = out[3] = 0;      /* the edges where */
    if( hf & GFX_H_MASKR ) out[316] = out[317] = out[318] = out[319] = 0;  /* columns come in */
  }

  if( text && video_state.cursor_on && video_state.cy == row ){
    int cx = video_state.cx;
    if( cx >= 0 && cx < TERM_COLS ) render_cursor( out + 4*cx, cells[cx], grow, gl );
  }
  if( !video_state.gfx_off ) gfx_csprite_line( out, y );   /* colour sprites on top */
}
