/* ==========================================================================
   render.c - scanline renderer

   For each cell, 8 pixels = 4 words:  word = bg2 ^ (fx2 & expand_tab[bits][i])
   with bg2 = background pixel doubled, fx2 = (foreground ^ background) doubled.

   On the RP2040 the loop over the cells is render_m0plus.S (assembly, ~33
   cycles per cell). render_line_c() is the portable version used by the host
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

static void __not_in_flash_func(render_line_c)( uint32_t *o, const cell_t *cells, const uint8_t *grow, int gl ){
  const bool rev = video_state.reverse;
  uint32_t last = 0xFFFFFFFFu, bg2 = 0, fx2 = 0;
  for( int x=0; x<TERM_COLS; x++, o += 4 ){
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

/* Scanline y is selected by the display mode of its row (gfx.h):
   text rows read the font, tile rows a tile bank, bitmap rows use the
   bitmap line as "glyph row" and attribute cells whose glyph = column. */
void __not_in_flash_func(render_line)( uint32_t *out, int y ){
  const int row = y / GLYPH_H, gl = y % GLYPH_H;
  const uint8_t mode = video_state.gfx_off ? GFX_ROW_TEXT : gfx_row_mode[row];
  const cell_t  *cells;
  const uint8_t *grow;
  bool text = true;
  if( mode == GFX_ROW_BITMAP ){
    int by = y + gfx_scroll;
    if( by >= GFX_H ) by -= GFX_H;
    cells = gfx_attr[by / GFX_ATTR_H];
    grow  = gfx_bitmap[by];
    text  = false;
  } else {
    cells = video_state.rows[row]->c;
    grow  = (mode >= GFX_ROW_TILES0) ? gfx_tiles[mode - GFX_ROW_TILES0][gl] : glyph_rows[gl];
  }

#ifdef VT_ASM_RENDER
  if( !video_state.reverse ){
    render_ctx_t ctx;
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
    render_cells_m0( out, cells, cells + TERM_COLS, &ctx );
  } else
#endif
    render_line_c( out, cells, grow, gl );

  if( text && video_state.cursor_on && video_state.cy == row ){
    int cx = video_state.cx;
    if( cx >= 0 && cx < TERM_COLS ) render_cursor( out + 4*cx, cells[cx], grow, gl );
  }
}
