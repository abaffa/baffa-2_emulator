/* ==========================================================================
   gfx.c - graphics extension (see gfx.h and docs/VT_COMMANDS.md)

   Packets: "ESC _ op header [data]". Multi-byte numbers are little endian.

     op  header bytes             data          frame-buffered
     M   r0 r1 mode               -             yes   row display modes
     V   lo hi                    -             yes   bitmap vertical scroll
     B   lo hi flags              -             yes   bitmap horizontal scroll (v5)
     h   first(2) n               n words       yes   scroll of each screen line (v5)
     j   first(2) n(2) v(2)       -             yes   the same scroll for n lines (v5)
     k   i c0 n v(2)              -             yes   column band i: n cells from c0 down v (v6)
     C   pattern fg bg            -             yes   clear bitmap + attributes
     A   x y w h fg bg            -             yes   colour attributes (8x8 blocks)
     X   id xlo xhi ylo yhi       -             yes   draw pattern, XOR
     O   id xlo xhi ylo yhi       -             yes   draw pattern, OR (set)
     E   id xlo xhi ylo yhi       -             yes   draw pattern, AND NOT (erase)
     W   id xlo xhi ylo yhi       -             yes   draw pattern, copy
     G   col row fg bg n          n codes       yes   raw glyph codes into text cells
     D   id w h                   w*h bytes     no    define pattern (w in bytes)
     L   offlo offhi lenlo lenhi  len bytes     no    load bitmap bytes at offset
     T   bank first count         count*16      no    define tiles (count 0 = 256)
     P   x y mode c               -             yes   plot one pixel
     N   x1 y1 x2 y2 mode c       -             yes   line, box or filled box
     J   x y mode c n             n dx,dy pairs yes   polyline (signed byte steps)
     I   img w h scale            (w+1)/2 x h   no    colour image, 4 bit pixels
     Y   pal c0 .. c15            -             yes   colour sprite palette
     H   n img pal x y            -             yes   colour sprite: place / hide
     U   flags                    -             yes   record / erase the drawing
     Z   cx cy r aspect mode c sx sy ex ey      yes   circle, ellipse or arc
     S   plane pat x y            -             yes   sprite plane: move (XOR)
     F   x y mode c               -             no    paint (flood fill)
     ?   x y                      -             no    point -> 05 'P' bit colour
     [                                                begin frame
     ]   ack                                          end frame (ack 1 = reply)
     K   mode                                         keyboard 0 normal / 1 game
     R                                                reset the graphics
     Q                                                query -> 05 'G' version

   Frames: ops between '[' and ']' go to the open batch buffer. ']' hands the
   buffer to core 1, which executes it right after the last visible scanline
   (gfx_vblank), within a time budget, while core 0 fills the other buffer.
   If both buffers are in use, core 0 waits (about two vblanks); this paces a
   program that sends frames faster than 60 per second. Ops outside a frame
   and the definition ops (D L T) are executed at once by core 0, after the
   pending frame (if any) has been drawn.
   ========================================================================== */
#include <string.h>
#include "gfx.h"
#include "../video/render.h"
#include "../video/video_tables.h"

#ifdef VT_TARGET
#include "pico/time.h"
#include "hardware/sync.h"
#define NOW_US()  time_us_32()
#define BARRIER() __dmb()
#else
#define NOW_US()  0u
#define BARRIER() ((void)0)
#endif

#define VBLANK_BUDGET_US 1000         /* of the 1430 us of blanking          */
#define WAIT_TIMEOUT_US  100000       /* no vblank: core 1 stopped, core 0 draws */

uint8_t  gfx_bitmap[GFX_H][GFX_BPL];
cell_t   gfx_attr[GFX_ATTR_ROWS][TERM_COLS];
uint8_t  gfx_tiles[GFX_TILE_BANKS][GLYPH_H][256];
volatile uint8_t  gfx_row_mode[TERM_ROWS];
volatile uint16_t gfx_scroll;
volatile uint16_t gfx_hscroll;              /* even, 0 - 638 (version 5)     */
volatile uint8_t  gfx_hflags;               /* GFX_H_WRAP, GFX_H_MASK ...    */
uint16_t gfx_hline[GFX_H];                  /* line scroll (ESC _ h)         */
gfx_cband_t gfx_cband[GFX_CBANDS];          /* column bands (ESC _ k)        */
volatile uint8_t gfx_ncband;
static gfx_cband_t cb_set[GFX_CBANDS];      /* (by index, as the host set them) */

/* --- patterns ------------------------------------------------------------ */
typedef struct { uint16_t off, cap; uint8_t w, h; } pattern_t;
static pattern_t pats[GFX_PATTERNS];
static uint8_t   pool[GFX_POOL_SIZE];
static uint32_t  pool_used;

/* --- frame buffers --------------------------------------------------------- */
static uint8_t   batch[2][GFX_BATCH_SIZE];
static uint8_t   open_idx;                  /* buffer being filled (core 0)     */
static uint32_t  open_len;
static bool      in_frame;
static volatile bool     committed;         /* other buffer waits for core 1    */
static volatile uint32_t c_len, c_pos;
static volatile bool     c_ack;
static volatile uint32_t frames_done;       /* acknowledged frames (core 1)    */
static uint32_t  frames_sent;               /* replies sent (core 0)           */

static bool      kbd_raw;

/* sprite planes (ESC _ S): pattern drawn with XOR, erased when moved */
#define GFX_PLANES 32
typedef struct { uint8_t pat, on; int16_t x, y; } plane_t;
static plane_t   planes[GFX_PLANES];

/* colour sprites (ESC _ I / Y / H, version 4): images of 4 bit pixels
   (index 0 = transparent, 1-15 = a colour of the sprite's palette), each
   pixel drawn sx x sy screen pixels (1, 2, 4 or 8). The renderer puts them
   over the scanline, on top of text, tiles and bitmap, which they do not
   change: nothing to erase, no XOR. Sprite n is over sprite n-1. */
typedef struct { uint16_t off, cap; uint8_t w, h, sxs, sys; } cimage_t;
typedef struct { uint8_t img, pal; int16_t x, y; } csprite_t;
static cimage_t  cimgs[GFX_CIMAGES];
static uint8_t   cpool[GFX_CPOOL_SIZE];
static uint32_t  cpool_used;
static uint8_t   cpal[GFX_CPALETTES][16];
static csprite_t csprites[GFX_CSPRITES];
static volatile uint8_t csp_list[GFX_CSPRITES];   /* the shown ones, in order */
static volatile uint8_t csp_n;
static uint8_t   csp_on[GFX_CSPRITES];

/* recorded drawing (ESC _ U): copies of the P N Z J packets executed while
   recording, replayed as erase by the next U with bit 0 */
static uint8_t   rec[GFX_REC_SIZE];
static uint32_t  rec_len;
static bool      rec_on;

/* paint: stack of seeds */
#define FILL_STACK 2048
static int16_t   fstack[FILL_STACK][2];

/* --- packet parser ------------------------------------------------------- */
enum { F_BATCH = 1, F_DATA = 2 };
typedef struct { char op; uint8_t hdr; uint8_t flags; } opdef_t;
static const opdef_t ops[] = {
  { 'M', 3, F_BATCH }, { 'V', 2, F_BATCH }, { 'B', 3, F_BATCH }, { 'C', 3, F_BATCH }, { 'A', 6, F_BATCH },
  { 'X', 5, F_BATCH }, { 'O', 5, F_BATCH }, { 'E', 5, F_BATCH }, { 'W', 5, F_BATCH },
  { 'G', 5, F_BATCH | F_DATA },
  { 'D', 3, F_DATA }, { 'L', 4, F_DATA }, { 'T', 3, F_DATA },
  { 'P', 6, F_BATCH }, { 'N', 10, F_BATCH }, { 'Z', 18, F_BATCH }, { 'S', 6, F_BATCH },
  { 'J', 7, F_BATCH | F_DATA }, { 'U', 1, F_BATCH },
  { 'h', 3, F_BATCH | F_DATA }, { 'j', 6, F_BATCH }, { 'k', 5, F_BATCH },
  { 'I', 4, F_DATA }, { 'Y', 17, F_BATCH }, { 'H', 7, F_BATCH },
  { 'F', 6, 0 }, { '?', 4, 0 },
  { '[', 0, 0 }, { ']', 1, 0 }, { 'K', 1, 0 }, { 'R', 0, 0 }, { 'Q', 0, 0 },
};

static const opdef_t *cur;
static uint8_t   pkt[8 + 2 * 255];               /* J: header + 255 steps */
static uint32_t  pkt_len, pkt_need;
static bool      in_data;
static uint32_t  data_left;
/* streaming destination of D / L / T */
static uint8_t  *dst;
static uint32_t  dst_pos, dst_size;
static uint8_t   t_bank, t_first;

static inline uint16_t u16( const uint8_t *p ){ return (uint16_t)(p[0] | (p[1] << 8)); }
static inline int16_t  s16( const uint8_t *p ){ return (int16_t)u16( p ); }

/* v mod GFX_H without the (flash resident) division helpers: core 1 code */
static inline int wrap_h( int v ){
  while( v < 0 )      v += GFX_H;
  while( v >= GFX_H ) v -= GFX_H;
  return v;
}

/* ------------------------------------------------------------------------
   Drawing (runs on core 1 for frames: everything here stays in RAM)
   ------------------------------------------------------------------------ */
/* One loop per operation, columns clipped once per pattern, rows wrap
   around the bitmap. Output byte j of a row = (src[j-1] << 8 | src[j]) >> s */
#define BLIT_ROWS(APPLY)                                                     \
  for( int r=0; r<h; r++, src += w ){                                        \
    uint8_t *d = gfx_bitmap[by] + xb;                                        \
    if( ++by == GFX_H ) by = 0;                                              \
    int j = j0;                                                              \
    uint32_t prev = j ? src[j-1] : 0;                                        \
    for( ; j<jw; j++ ){                                                      \
      uint32_t c = src[j];                                                   \
      uint32_t v = ((prev << 8) | c) >> s;                                   \
      prev = c;                                                              \
      APPLY( d[j], (uint8_t)v, (j ? 0xFFu : 0xFFu >> s) );                   \
    }                                                                        \
    if( j < j1 ) APPLY( d[j], (uint8_t)(prev << (8 - s)), (0xFFu << (8 - s)) ); \
  }
#define A_XOR(d, v, m)  (d) ^= (v)
#define A_OR(d, v, m)   (d) |= (v)
#define A_ERASE(d, v, m) (d) &= (uint8_t)~(v)
#define A_COPY(d, v, m) (d) = (uint8_t)(((d) & ~(m)) | (v))

static void __not_in_flash_func(blit1)( uint8_t op, const pattern_t *p, int x, int y ){
  const int w = p->w, h = p->h;
  if( !h ) return;
  const uint8_t *src = pool + p->off;
  const int s = x & 7, xb = x >> 3;                 /* floor for negative x */
  int j0 = xb < 0 ? -xb : 0;                        /* visible output bytes */
  int j1 = w + (s ? 1 : 0);
  if( xb + j1 > GFX_BPL ) j1 = GFX_BPL - xb;
  if( j0 >= j1 ) return;
  const int jw = j1 < w ? j1 : w;                   /* bytes with src[j]    */
  int by = wrap_h( y );
  switch( op ){
    case 'X': BLIT_ROWS( A_XOR );   break;
    case 'O': BLIT_ROWS( A_OR );    break;
    case 'E': BLIT_ROWS( A_ERASE ); break;
    default:  BLIT_ROWS( A_COPY );  break;
  }
}

/* with GFX_H_WRAP (ESC _ B, version 5) a pattern also wraps around the
   bitmap horizontally: x taken mod 640, the part past the right edge drawn
   again at the left. Without it, clipped as before */
static void __not_in_flash_func(blit)( uint8_t op, const pattern_t *p, int x, int y ){
  if( !(gfx_hflags & GFX_H_WRAP) ){ blit1( op, p, x, y ); return; }
  while( x < 0 )      x += GFX_W;
  while( x >= GFX_W ) x -= GFX_W;
  blit1( op, p, x, y );
  if( x + 8 * p->w > GFX_W ) blit1( op, p, x - GFX_W, y );
}

static void __not_in_flash_func(fill_attr)( int x, int y, int w, int h, uint8_t fg, uint8_t bg ){
  for( int r=y; r<y+h && r<GFX_ATTR_ROWS; r++ )
    for( int c=x; c<x+w && c<TERM_COLS; c++ )
      gfx_attr[r][c] = CELL( c, fg, bg, 0 );
}


/* ------------------------------------------------------------------------
   Drawing primitives (P N Z F). mode: bits 0-1 = 0 set, 1 clear, 2 xor;
   N: bit 2 box, bit 3 filled box; Z: bit 4 arc; bit 7 = keep attributes.
   Setting or inverting a pixel also gives its 8x8 block the foreground c
   (colour clash, as on the MSX screen 2 and the ZX Spectrum).
   Coordinates are bitmap pixels, clipped to 640x480.
   ------------------------------------------------------------------------ */
enum { DM_SET, DM_CLEAR, DM_XOR, DM_BOX = 4, DM_FILL = 8, DM_ARC = 16, DM_NOATTR = 0x80 };

static inline __attribute__((always_inline)) void plot_i( int x, int y, uint8_t mode, uint8_t c ){
  if( (unsigned)x >= GFX_W || (unsigned)y >= GFX_H ) return;
  uint8_t *b = &gfx_bitmap[y][x >> 3];
  const uint8_t m = (uint8_t)(0x80 >> (x & 7));
  switch( mode & 3 ){
    case DM_SET:   *b |= m; break;
    case DM_CLEAR: *b &= (uint8_t)~m; return;
    default:       *b ^= m; break;
  }
  if( !(mode & DM_NOATTR) ){
    cell_t *a = &gfx_attr[y >> 3][x >> 3];
    *a = (*a & ~0xFF00u) | ((uint32_t)c << 8);
  }
}

static void __not_in_flash_func(plot)( int x, int y, uint8_t mode, uint8_t c ){
  plot_i( x, y, mode, c );
}

static inline bool pixel( int x, int y ){
  return (gfx_bitmap[y][x >> 3] << (x & 7)) & 0x80;
}

/* does this mode give the touched 8x8 blocks the foreground colour? */
static inline bool sets_attr( uint8_t mode ){
  return !(mode & DM_NOATTR) && (mode & 3) != DM_CLEAR;
}

/* foreground c on attribute cells [b0..b1] of attribute row ar */
static inline void attr_fg( int ar, int b0, int b1, uint8_t c ){
  cell_t *a = &gfx_attr[ar][b0];
  const uint32_t f = (uint32_t)c << 8;
  for( int n = b1 - b0; n >= 0; n--, a++ ) *a = (*a & ~0xFF00u) | f;
}

/* bitmap bits of pixels x0..x1 (clipped, x0 <= x1) of line y, no attributes:
   edge bytes with a mask, whole bytes in between (words when aligned).
   Core 1 code: no memset, which the SDK keeps in flash */
#if defined(__GNUC__) && !defined(__clang__)
#define NO_LIBCALLS __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define NO_LIBCALLS
#endif
static void NO_LIBCALLS __not_in_flash_func(span)( int x0, int x1, int y, uint8_t mode ){
  uint8_t *row = gfx_bitmap[y];
  int b0 = x0 >> 3, b1 = x1 >> 3;
  uint8_t m0 = (uint8_t)(0xFFu >> (x0 & 7));
  const uint8_t m1 = (uint8_t)(0xFFu << (7 - (x1 & 7)));
  const int op = mode & 3;
  if( b0 == b1 ) m0 &= m1;
  switch( op ){
    case DM_SET:   row[b0] |= m0; break;
    case DM_CLEAR: row[b0] &= (uint8_t)~m0; break;
    default:       row[b0] ^= m0; break;
  }
  if( b0 == b1 ) return;
  int i = b0 + 1;
  if( op == DM_SET || op == DM_CLEAR ){
    const uint8_t v = op == DM_SET ? 0xFF : 0x00;
    for( ; i < b1 && ((uintptr_t)(row + i) & 3); i++ ) row[i] = v;
    const uint32_t w = v * 0x01010101u;
    for( ; i + 4 <= b1; i += 4 ) *(uint32_t *)(row + i) = w;
    for( ; i < b1; i++ ) row[i] = v;
  } else {
    for( ; i < b1 && ((uintptr_t)(row + i) & 3); i++ ) row[i] ^= 0xFF;
    for( ; i + 4 <= b1; i += 4 ) *(uint32_t *)(row + i) ^= 0xFFFFFFFFu;
    for( ; i < b1; i++ ) row[i] ^= 0xFF;
  }
  switch( op ){
    case DM_SET:   row[b1] |= m1; break;
    case DM_CLEAR: row[b1] &= (uint8_t)~m1; break;
    default:       row[b1] ^= m1; break;
  }
}

static void __not_in_flash_func(hline)( int x0, int x1, int y, uint8_t mode, uint8_t c ){
  if( x0 > x1 ){ int t = x0; x0 = x1; x1 = t; }
  if( (unsigned)y >= GFX_H || x1 < 0 || x0 >= GFX_W ) return;
  if( x0 < 0 ) x0 = 0;
  if( x1 >= GFX_W ) x1 = GFX_W - 1;
  span( x0, x1, y, mode );
  if( sets_attr( mode ) ) attr_fg( y >> 3, x0 >> 3, x1 >> 3, c );
}

/* pixels (x, y0..y1), y0 <= y1, clipped here */
static void __not_in_flash_func(vline)( int x, int y0, int y1, uint8_t mode, uint8_t c ){
  if( (unsigned)x >= GFX_W || y1 < 0 || y0 >= GFX_H ) return;
  if( y0 < 0 ) y0 = 0;
  if( y1 >= GFX_H ) y1 = GFX_H - 1;
  uint8_t *b = &gfx_bitmap[y0][x >> 3];
  const uint8_t m = (uint8_t)(0x80 >> (x & 7));
  switch( mode & 3 ){
    case DM_SET:   for( int y=y0; y<=y1; y++, b += GFX_BPL ) *b |= m; break;
    case DM_CLEAR: for( int y=y0; y<=y1; y++, b += GFX_BPL ) *b &= (uint8_t)~m; break;
    default:       for( int y=y0; y<=y1; y++, b += GFX_BPL ) *b ^= m; break;
  }
  if( sets_attr( mode ) )
    for( int ar = y0 >> 3; ar <= (y1 >> 3); ar++ ) attr_fg( ar, x >> 3, x >> 3, c );
}

/* Bresenham; the attribute is written once per 8x8 block entered.
   skip: bit 0 leaves out the first pixel, bit 1 the last (polyline joints) */
enum { SKIP_FIRST = 1, SKIP_LAST = 2 };
static void __not_in_flash_func(line)( int x0, int y0, int x1, int y1, uint8_t mode, uint8_t c, int skip ){
  if( y0 == y1 || x0 == x1 ){                       /* straight: move the ends */
    const int hor = y0 == y1;
    int a = hor ? x0 : y0, b = hor ? x1 : y1;
    const int st = b > a ? 1 : -1;
    if( skip & SKIP_FIRST ){ if( a == b ) return; a += st; }
    if( skip & SKIP_LAST ){  if( a == b ) return; b -= st; }
    if( a > b ){ int t = a; a = b; b = t; }
    if( hor ) hline( a, b, y0, mode, c ); else vline( x0, a, b, mode, c );
    return;
  }
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  const int op = mode & 3;
  const bool attr = sets_attr( mode );
  const uint32_t f = (uint32_t)c << 8;
  if( (unsigned)x0 < GFX_W && (unsigned)y0 < GFX_H &&
      (unsigned)x1 < GFX_W && (unsigned)y1 < GFX_H ){
    /* both ends visible: every pixel is. A byte pointer and a mask are
       stepped; the pixel count is max(|dx|, |dy|) + 1 (the major axis moves
       at every step); one loop per operation and x direction */
    uint8_t *b = &gfx_bitmap[y0][x0 >> 3];
    cell_t  *a = &gfx_attr[y0 >> 3][x0 >> 3];
    uint32_t m = 0x80u >> (x0 & 7);
    const int bstep = sy * GFX_BPL, astep = sy * TERM_COLS;
    int yc = sy > 0 ? 8 - (y0 & 7) : (y0 & 7) + 1;     /* lines left in block */
    int n = (dx > -dy ? dx : -dy) + 1;
    bool fresh = attr;
#define L_XR  { m >>= 1; if( !m ){ m = 0x80; b++; a++; fresh = attr; } }
#define L_XL  { m <<= 1; if( m > 0x80 ){ m = 0x01; b--; a--; fresh = attr; } }
#define L_STEP(XSTEP) {                                                      \
      const int e2 = 2 * err;                                                \
      if( e2 >= dy ){ err += dy; XSTEP }                                     \
      if( e2 <= dx ){ err += dx; b += bstep;                                 \
                      if( --yc == 0 ){ yc = 8; a += astep; fresh = attr; } } }
#define L_RUN(APPLY, XSTEP) {                                                \
      if( skip & SKIP_FIRST ){ n--; L_STEP(XSTEP) }                          \
      if( skip & SKIP_LAST ) n--;                                            \
      while( n > 0 ){                                                        \
        APPLY;                                                               \
        if( fresh ){ *a = (*a & ~0xFF00u) | f; fresh = false; }              \
        if( --n ) L_STEP(XSTEP)                                              \
      } }
    if( sx > 0 ) switch( op ){
      case DM_SET:   L_RUN( *b |= (uint8_t)m, L_XR ); break;
      case DM_CLEAR: L_RUN( *b &= (uint8_t)~m, L_XR ); break;
      default:       L_RUN( *b ^= (uint8_t)m, L_XR ); break;
    } else switch( op ){
      case DM_SET:   L_RUN( *b |= (uint8_t)m, L_XL ); break;
      case DM_CLEAR: L_RUN( *b &= (uint8_t)~m, L_XL ); break;
      default:       L_RUN( *b ^= (uint8_t)m, L_XL ); break;
    }
#undef L_XR
#undef L_XL
#undef L_STEP
#undef L_RUN
    return;
  }
  cell_t *last = NULL;
  bool first = (skip & SKIP_FIRST) != 0;
  for( ;; ){
    const bool end = x0 == x1 && y0 == y1;
    if( !first && !(end && (skip & SKIP_LAST)) &&
        (unsigned)x0 < GFX_W && (unsigned)y0 < GFX_H ){
      uint8_t *b = &gfx_bitmap[y0][x0 >> 3];
      const uint8_t m = (uint8_t)(0x80 >> (x0 & 7));
      if( op == DM_SET ) *b |= m;
      else if( op == DM_CLEAR ) *b &= (uint8_t)~m;
      else *b ^= m;
      if( attr ){
        cell_t *a = &gfx_attr[y0 >> 3][x0 >> 3];
        if( a != last ){ *a = (*a & ~0xFF00u) | f; last = a; }
      }
    }
    first = false;
    if( end ) break;
    int e2 = 2 * err;
    if( e2 >= dy ){ err += dy; x0 += sx; }
    if( e2 <= dx ){ err += dx; y0 += sy; }
  }
}

static void __not_in_flash_func(box)( int x0, int y0, int x1, int y1, uint8_t mode, uint8_t c ){
  if( y0 > y1 ){ int t = y0; y0 = y1; y1 = t; }
  if( mode & DM_FILL ){
    if( x0 > x1 ){ int t = x0; x0 = x1; x1 = t; }
    if( y0 < 0 ) y0 = 0;
    if( y1 >= GFX_H ) y1 = GFX_H - 1;
    if( x0 < 0 ) x0 = 0;
    if( x1 >= GFX_W ) x1 = GFX_W - 1;
    if( y0 > y1 || x0 > x1 ) return;
    for( int y=y0; y<=y1; y++ ) span( x0, x1, y, mode );
    if( sets_attr( mode ) )                          /* once per block row */
      for( int ar = y0 >> 3; ar <= (y1 >> 3); ar++ ) attr_fg( ar, x0 >> 3, x1 >> 3, c );
    return;
  }
  hline( x0, x1, y0, mode, c );                     /* each pixel once (XOR) */
  if( y1 != y0 ) hline( x0, x1, y1, mode, c );
  if( y1 - y0 >= 2 ){
    vline( x0, y0 + 1, y1 - 1, mode, c );
    if( x1 != x0 ) vline( x1, y0 + 1, y1 - 1, mode, c );
  }
}

/* arc test: P = (px, py) with y up, arc counter-clockwise from S to E.
   The S x E terms are fixed per circle (circle() sets them); the per-pixel
   products fit in 32 bits (|S|,|E| <= 32768, |P| <= 4095): no 64-bit helpers */
static int32_t arc_s[2], arc_e[2];
static bool    arc_same, arc_small;                 /* S == E direction, cse >= 0 */
static bool __not_in_flash_func(in_arc)( int px, int py ){
  if( arc_same ) return true;
  int32_t csp = arc_s[0] * py - arc_s[1] * px;
  int32_t cpe = px * arc_e[1] - py * arc_e[0];
  if( arc_small ) return csp >= 0 && cpe >= 0;       /* up to 180 degrees  */
  return !(csp < 0 && cpe < 0);                      /* more than 180      */
}

/* the 4 symmetric points, each one once (XOR): (dx,dy) (-dx,dy) (dx,-dy) (-dx,-dy) */
static inline __attribute__((always_inline)) void plot4( int cx, int cy, int dx, int dy, uint8_t mode, uint8_t c ){
  if( !(mode & DM_ARC) ){
    plot_i( cx + dx, cy + dy, mode, c );
    if( dx ) plot_i( cx - dx, cy + dy, mode, c );
    if( dy ){
      plot_i( cx + dx, cy - dy, mode, c );
      if( dx ) plot_i( cx - dx, cy - dy, mode, c );
    }
    return;
  }
  if( in_arc( dx, -dy ) ) plot_i( cx + dx, cy + dy, mode, c );
  if( dx && in_arc( -dx, -dy ) ) plot_i( cx - dx, cy + dy, mode, c );
  if( dy ){
    if( in_arc( dx, dy ) ) plot_i( cx + dx, cy - dy, mode, c );
    if( dx && in_arc( -dx, dy ) ) plot_i( cx - dx, cy - dy, mode, c );
  }
}

/* midpoint ellipse; 32-bit arithmetic up to radius 700 (no overflow: the
   terms are below 2 * 700^3), the original 64-bit loop above that */
#define ELLIPSE_LOOP(T)                                                      \
  {                                                                          \
    T a2 = (T)rx * rx, b2 = (T)ry * ry;                                      \
    int x = 0, y = ry;                                                       \
    T px = 0, py = 2 * a2 * y;                                               \
    T p = b2 - a2 * ry + a2 / 4;                                             \
    while( px < py ){                                                        \
      plot4( cx, cy, x, y, mode, c );                                        \
      x++; px += 2 * b2;                                                     \
      if( p < 0 ) p += b2 + px;                                              \
      else { y--; py -= 2 * a2; p += b2 + px - py; }                         \
    }                                                                        \
    p = REGION2_START( T );                                                  \
    while( y >= 0 ){                                                         \
      plot4( cx, cy, x, y, mode, c );                                        \
      y--; py -= 2 * a2;                                                     \
      if( p > 0 ) p += a2 - py;                                              \
      else { x++; px += 2 * b2; p += a2 - py + px; }                         \
    }                                                                        \
  }

/* b2 (2x+1)^2 / 4 + a2 (y-1)^2 - a2 b2 = b2 (x^2+x) + b2/4 + a2 (y-1)^2 - a2 b2.
   The result is small (it is the midpoint error); with 32 bits the products
   wrap but the unsigned sum is exact. 64 bits: the original expression. */
#define REGION2_START(T) ( sizeof(T) == 4 ?                                  \
    (T)(int32_t)( (uint32_t)b2 * ((uint32_t)x * (uint32_t)x + (uint32_t)x)    \
                + (uint32_t)b2 / 4                                           \
                + (uint32_t)a2 * ((uint32_t)(y - 1) * (uint32_t)(y - 1))     \
                - (uint32_t)a2 * (uint32_t)b2 ) :                            \
    (T)( (int64_t)b2 * (2 * (int64_t)x + 1) * (2 * (int64_t)x + 1) / 4      \
       + (int64_t)a2 * ((int64_t)y - 1) * ((int64_t)y - 1)                  \
       - (int64_t)a2 * b2 ) )

/* unsigned n / d (d > 0) in RAM: the SDK division helper lives in flash */
static uint32_t __not_in_flash_func(udiv)( uint32_t n, uint32_t d ){
  uint32_t q = 0, r = 0;
  for( int i=31; i>=0; i-- ){
    r = (r << 1) | ((n >> i) & 1u);
    if( r >= d ){ r -= d; q |= 1u << i; }
  }
  return q;
}

static void __not_in_flash_func(ellipse)( int cx, int cy, int rx, int ry, uint8_t mode, uint8_t c ){
  if( rx < 0 || ry < 0 ) return;
  if( rx > 4095 ) rx = 4095;
  if( ry > 4095 ) ry = 4095;
  if( !rx || !ry ){                                  /* flat: a line     */
    for( int d=0; d<=rx; d++ ) plot4( cx, cy, d, 0, mode, c );
    for( int d=1; d<=ry; d++ ) plot4( cx, cy, 0, d, mode, c );
    return;
  }
  if( rx <= 700 && ry <= 700 ) ELLIPSE_LOOP( int32_t )
  else                         ELLIPSE_LOOP( int64_t )
}

static void __not_in_flash_func(circle)( const uint8_t *p ){
  int cx = s16( p+1 ), cy = s16( p+3 ), r = s16( p+5 );
  unsigned asp = u16( p+7 );                         /* 8.8: ry / rx      */
  uint8_t mode = p[9], c = p[10];
  arc_s[0] = s16( p+11 ); arc_s[1] = s16( p+13 );
  arc_e[0] = s16( p+15 ); arc_e[1] = s16( p+17 );
  {                                   /* S x E and S . E: compare the products */
    const int32_t c1 = arc_s[0] * arc_e[1], c2 = arc_s[1] * arc_e[0];
    const int32_t d1 = arc_s[0] * arc_e[0], d2 = arc_s[1] * arc_e[1];
    arc_same  = c1 == c2 && d1 > -d2;
    arc_small = c1 >= c2;
  }
  if( r < 0 ) return;
  int rx = r, ry = r;
  if( asp < 256 ) ry = (int)(((int32_t)r * asp + 128) >> 8);
  else if( asp > 256 ) rx = (int)udiv( (uint32_t)r * 256 + asp / 2, asp );
  ellipse( cx, cy, rx, ry, mode, c );
}

/* scanline flood fill of the clear pixels around (x,y) */
static void paint( int x, int y, uint8_t mode, uint8_t c ){
  if( (unsigned)x >= GFX_W || (unsigned)y >= GFX_H || pixel( x, y ) ) return;
  mode = (uint8_t)((mode & DM_NOATTR) | DM_SET);
  int sp = 0;
  fstack[sp][0] = (int16_t)x; fstack[sp][1] = (int16_t)y; sp++;
  while( sp ){
    sp--;
    x = fstack[sp][0]; y = fstack[sp][1];
    if( pixel( x, y ) ) continue;
    int xl = x, xr = x;
    while( xl > 0 && !pixel( xl - 1, y ) ) xl--;
    while( xr < GFX_W - 1 && !pixel( xr + 1, y ) ) xr++;
    hline( xl, xr, y, mode, c );
    for( int ny = y - 1; ny <= y + 1; ny += 2 ){
      if( (unsigned)ny >= GFX_H ) continue;
      bool run = false;
      for( int i=xl; i<=xr; i++ ){
        if( !pixel( i, ny ) ){
          if( !run && sp < FILL_STACK ){ fstack[sp][0] = (int16_t)i; fstack[sp][1] = (int16_t)ny; sp++; }
          run = true;
        } else run = false;
      }
    }
  }
}

/* the list of shown colour sprites, in order of n (the renderer reads it) */
static void __not_in_flash_func(csp_rebuild)(void){
  uint8_t n = 0;
  for( int i=0; i<GFX_CSPRITES; i++ ) if( csp_on[i] ) csp_list[n++] = (uint8_t)i;
  csp_n = n;
}
static void csp_clear(void){
  csp_n = 0;
  memset( csp_on, 0, sizeof csp_on );
}
static void __not_in_flash_func(csprite_set)( const uint8_t *p ){
  if( p[1] >= GFX_CSPRITES ) return;
  csprite_t *sp = &csprites[p[1]];
  sp->img = p[2];
  sp->pal = (uint8_t)(p[3] & (GFX_CPALETTES - 1));
  sp->x = s16( p+4 );
  sp->y = s16( p+6 );
  uint8_t on = p[2] < GFX_CIMAGES && cimgs[p[2]].w;
  if( on != csp_on[p[1]] ){ csp_on[p[1]] = on; csp_rebuild(); }
}

#ifdef VT_ASM_RENDER
void csprite_row4_m0( uint32_t *ow, const uint8_t *src, int nbytes, const uint32_t *cp );
#endif
/* the palettes as video pixels doubled in a word (refreshed every frame) */
static uint32_t  cpal32[GFX_CPALETTES][16];
static void __not_in_flash_func(cpal_refresh)(void){
  for( int p=0; p<GFX_CPALETTES; p++ )
    for( int i=0; i<16; i++ ) cpal32[p][i] = pal32[cpal[p][i]];
}

/* one pixel of colour c from x to x+sx-1, clipped to the line */
static inline void cs_slow( uint16_t *o, int x, int sx, uint32_t c ){
  int a = x < 0 ? 0 : x, b = x + sx;
  if( b > SCREEN_W ) b = SCREEN_W;
  for( ; a < b; a++ ) o[a] = (uint16_t)c;
}

/* the colour sprites over scanline y (screen coordinates); at most
   GFX_CSP_LINE of them on one line (the time of a scanline) */
#define GFX_CSP_LINE 8                 /* (render_check: 8 on a text line fit) */
void __not_in_flash_func(gfx_csprite_line)( uint32_t *out, int y ){
  const int n = csp_n;
  uint16_t *o = (uint16_t *)out;
  int drawn = 0;
  for( int k=0; k<n; k++ ){
    const csprite_t *sp = &csprites[csp_list[k]];
    const cimage_t *im = &cimgs[sp->img];
    const int dy = y - sp->y;
    if( dy < 0 ) continue;
    const int row = dy >> im->sys;
    if( row >= im->h || !im->w ) continue;
    if( ++drawn > GFX_CSP_LINE ) break;
    const int sxs = im->sxs, sx = 1 << sxs, w = im->w;
    const uint8_t *src = cpool + im->off + row * ((w + 1) >> 1);
    const uint32_t *cp = cpal32[sp->pal];
    int x = sp->x;
    /* pixels i0..i1-1 lie wholly on the line; the ones cut by an edge go slowly */
    int i0 = x >= 0 ? 0 : (-x + sx - 1) >> sxs;
    int i1 = (SCREEN_W - x) >> sxs;
    if( i1 > w ) i1 = w;
    if( i0 > w || i1 < 0 ) continue;                  /* (all off the line) */
    if( i0 > 0 ){                                     /* cut at the left   */
      const int i = i0 - 1;
      uint32_t v = src[i >> 1]; v = (i & 1) ? (v & 15) : (v >> 4);
      if( v ) cs_slow( o, x + (i << sxs), sx, cp[v] );
    }
    if( i1 < w && i1 >= 0 ){                          /* cut at the right  */
      uint32_t v = src[i1 >> 1]; v = (i1 & 1) ? (v & 15) : (v >> 4);
      if( v ) cs_slow( o, x + (i1 << sxs), sx, cp[v] );
    }
    int i = i0, xi = x + (i0 << sxs);
    if( sxs == 2 && !(xi & 1) ){                      /* 4 pixels: 2 words */
      uint32_t *ow = (uint32_t *)(o + xi);
      if( (i & 1) && i < i1 ){                        /* to a byte start   */
        uint32_t v = src[i >> 1] & 15;
        if( v ){ ow[0] = ow[1] = cp[v]; }
        ow += 2; i++;
      }
      const uint8_t *b = src + (i >> 1);
#ifdef VT_ASM_RENDER
      const int nb = (i1 - i) >> 1;                   /* whole bytes       */
      csprite_row4_m0( ow, b, nb, cp );
      ow += 4 * nb; b += nb; i += 2 * nb;
#else
      for( ; i + 1 < i1; i += 2, ow += 4 ){
        const uint32_t v = *b++;
        if( v >> 4 ){ const uint32_t c = cp[v >> 4]; ow[0] = c; ow[1] = c; }
        if( v & 15 ){ const uint32_t c = cp[v & 15]; ow[2] = c; ow[3] = c; }
      }
#endif
      if( i < i1 ){ const uint32_t v = *b >> 4; if( v ){ ow[0] = ow[1] = cp[v]; } }
    } else if( sxs && !(xi & 1) ){                    /* 2^s pixels: words */
      const int wpp = sx >> 1;
      uint32_t *ow = (uint32_t *)(o + xi);
      for( ; i < i1; i++, ow += wpp ){
        uint32_t v = src[i >> 1]; v = (i & 1) ? (v & 15) : (v >> 4);
        if( v ){ const uint32_t c = cp[v]; for( int q=0; q<wpp; q++ ) ow[q] = c; }
      }
    } else {                                          /* 1 pixel or odd x  */
      for( ; i < i1; i++, xi += sx ){
        uint32_t v = src[i >> 1]; v = (i & 1) ? (v & 15) : (v >> 4);
        if( v ){ const uint16_t c = (uint16_t)cp[v]; for( int q=0; q<sx; q++ ) o[xi+q] = c; }
      }
    }
  }
}

static void __not_in_flash_func(sprite_plane)( const uint8_t *p ){
  if( p[1] >= GFX_PLANES ) return;
  plane_t *pl = &planes[p[1]];
  if( pl->on ) blit( 'X', &pats[pl->pat], pl->x, pl->y );
  pl->on = p[2] != 0xFF;
  pl->pat = p[2]; pl->x = s16( p+3 ); pl->y = s16( p+5 );
  if( pl->on ) blit( 'X', &pats[pl->pat], pl->x, pl->y );
}

static inline uint32_t draw_op_len( const uint8_t *p ){
  switch( p[0] ){
    case 'P': return 7;
    case 'N': return 11;
    case 'Z': return 19;
    default:  return 8u + 2u * p[7];
  }
}

/* the bands set (n > 0) into gfx_cband, by first column */
static void cband_sort(void){
  gfx_cband_t t[GFX_CBANDS];
  int n = 0;
  for( int i=0; i<GFX_CBANDS; i++ ) if( cb_set[i].n ) t[n++] = cb_set[i];
  for( int i=1; i<n; i++ )
    for( int j=i; j>0 && t[j].c0 < t[j-1].c0; j-- ){ gfx_cband_t u = t[j]; t[j] = t[j-1]; t[j-1] = u; }
  for( int i=0; i<n; i++ ) gfx_cband[i] = t[i];
  gfx_ncband = (uint8_t)n;
}

/* polyline: n steps (signed bytes) from (x, y). Each joint is drawn once
   (XOR safe); a closed outline does not draw its start twice either */
static uint32_t __not_in_flash_func(polyline)( const uint8_t *p ){
  const int n = p[7];
  const uint8_t mode = (uint8_t)(p[5] & (3 | DM_NOATTR)), c = p[6];
  const int8_t *d = (const int8_t *)(p + 8);
  int x = s16( p+1 ), y = s16( p+3 );
  int ex = x, ey = y;
  for( int i=0; i<n; i++ ){ ex += d[2*i]; ey += d[2*i+1]; }
  const bool closed = n >= 2 && ex == x && ey == y;
  for( int i=0; i<n; i++ ){
    const int nx = x + d[2*i], ny = y + d[2*i+1];
    int skip = i ? SKIP_FIRST : 0;
    if( closed && i == n-1 ) skip |= SKIP_LAST;
    line( x, y, nx, ny, mode, c, skip );
    x = nx; y = ny;
  }
  return 8u + 2u * (uint32_t)n;
}

/* the drawing primitives that can be recorded: returns the packet length */
static uint32_t __not_in_flash_func(draw_op)( const uint8_t *p ){
  switch( p[0] ){
    case 'P':
      plot( s16( p+1 ), s16( p+3 ), p[5], p[6] );
      return 7;
    case 'N':
      if( p[9] & (DM_BOX | DM_FILL) ) box( s16( p+1 ), s16( p+3 ), s16( p+5 ), s16( p+7 ), p[9], p[10] );
      else line( s16( p+1 ), s16( p+3 ), s16( p+5 ), s16( p+7 ), p[9], p[10], 0 );
      return 11;
    case 'Z':
      circle( p );
      return 19;
    default:                                          /* 'J'               */
      return polyline( p );
  }
}

static void NO_LIBCALLS __not_in_flash_func(rec_add)( const uint8_t *p, uint32_t n ){
  if( rec_len + n > GFX_REC_SIZE ) return;          /* full: not recorded */
  uint8_t *d = rec + rec_len;
  for( uint32_t i=0; i<n; i++ ) d[i] = p[i];
  rec_len += n;
}

/* draws the recorded packets again as erase: set -> clear, XOR -> XOR
   (restores what was under it), clear -> skipped; attributes untouched */
static void __not_in_flash_func(rec_erase)(void){
  for( uint32_t pos=0; pos<rec_len; ){
    uint8_t *p = rec + pos;
    const int mi = (p[0] == 'N' || p[0] == 'Z') ? 9 : 5;
    const uint8_t m = p[mi];
    uint32_t n;
    if( (m & 3) == DM_CLEAR ) n = draw_op_len( p );
    else {
      if( (m & 3) == DM_SET ) p[mi] = (uint8_t)((m & ~3u) | DM_CLEAR | DM_NOATTR);
      else                    p[mi] = (uint8_t)(m | DM_NOATTR);
      n = draw_op( p );
    }
    pos += n;
  }
  rec_len = 0;
}

/* executes one packet, returns its length */
static uint32_t __not_in_flash_func(exec_op)( const uint8_t *p ){
  switch( p[0] ){
    case 'P': case 'N': case 'Z': case 'J': {
      const uint32_t n = draw_op( p );
      if( rec_on ) rec_add( p, n );
      return n;
    }
    case 'U':
      if( p[1] & 1 ) rec_erase();
      if( p[1] & 2 ) rec_len = 0;
      rec_on = (p[1] & 2) != 0;
      return 2;
    case 'M':
      if( p[3] < GFX_ROW_MODES )
        for( int r=p[1]; r<=p[2] && r<TERM_ROWS; r++ ) gfx_row_mode[r] = p[3];
      return 4;
    case 'V':
      gfx_scroll = (uint16_t)wrap_h( u16( p+1 ) );
      return 3;
    case 'h': {                                       /* version 5: lines  */
      const int f0 = u16( p+1 ), n = p[3];
      for( int i=0; i<n; i++ ){
        int v = s16( p + 4 + 2*i );
        while( v < 0 )      v += GFX_W;
        while( v >= GFX_W ) v -= GFX_W;
        if( f0 + i < GFX_H ) gfx_hline[f0 + i] = (uint16_t)(v & ~1);
      }
      return 4u + 2u * (uint32_t)n;
    }
    case 'j': {                                       /* a band of lines   */
      int v = s16( p+5 );
      while( v < 0 )      v += GFX_W;
      while( v >= GFX_W ) v -= GFX_W;
      const int f0 = u16( p+1 );
      int n = u16( p+3 );
      if( f0 + n > GFX_H ) n = GFX_H - f0;
      for( int i=0; i<n; i++ ) gfx_hline[f0 + i] = (uint16_t)(v & ~1);
      return 7;
    }
    case 'k': {                                       /* version 6: columns */
      const int i = p[1];
      if( i < GFX_CBANDS ){
        int c0 = p[2], n = p[3], v = s16( p+4 );
        while( v < 0 )      v += GFX_H;
        while( v >= GFX_H ) v -= GFX_H;
        if( c0 >= TERM_COLS ) n = 0;
        if( c0 + n > TERM_COLS ) n = TERM_COLS - c0;
        cb_set[i].c0 = (uint8_t)c0; cb_set[i].n = (uint8_t)n; cb_set[i].v = (uint16_t)v;
        cband_sort();
      }
      return 6;
    }
    case 'B': {                                       /* version 5         */
      int v = (int)u16( p+1 );
      while( v >= GFX_W ) v -= GFX_W;
      gfx_hscroll = (uint16_t)(v & ~1);               /* 2 pixel steps     */
      gfx_hflags = p[3];
      return 4;
    }
    case 'C': {
      uint32_t pat = p[1] * 0x01010101u;
      for( int i=0; i<GFX_PLANES; i++ ) planes[i].on = 0;
      csp_clear();                                    /* (screen cleared)   */
      rec_len = 0;                                    /* nothing to erase   */
      uint32_t *b = (uint32_t *)gfx_bitmap;
      for( unsigned i=0; i<sizeof(gfx_bitmap)/4; i++ ) b[i] = pat;
      fill_attr( 0, 0, TERM_COLS, GFX_ATTR_ROWS, p[2], p[3] );
      return 4;
    }
    case 'A':
      fill_attr( p[1], p[2], p[3], p[4], p[5], p[6] );
      return 7;
    case 'X': case 'O': case 'E': case 'W':
      blit( p[0], &pats[p[1]], s16( p+2 ), s16( p+4 ) );
      return 6;
    case 'S':
      sprite_plane( p );
      return 7;
    case 'Y':
      if( p[1] < GFX_CPALETTES )
        for( int i=0; i<16; i++ ) cpal[p[1]][i] = p[2+i];
      cpal_refresh();
      return 18;
    case 'H':
      csprite_set( p );
      return 8;
    case 'G': {
      int col = p[1], row = p[2], n = p[5];
      if( row < TERM_ROWS ){
        cell_t *c = video_state.rows[row]->c;
        for( int i=0; i<n && col+i < TERM_COLS; i++ ) c[col+i] = CELL( p[6+i], p[3], p[4], 0 );
      }
      return 6u + p[5];
    }
    default:
      return 1;                                       /* never queued       */
  }
}

static void __not_in_flash_func(run_committed)( bool budget ){
  const uint32_t t0 = NOW_US();
  const uint8_t *b = batch[open_idx ^ 1];
  while( c_pos < c_len ){
    c_pos += exec_op( b + c_pos );
    if( budget && NOW_US() - t0 > VBLANK_BUDGET_US ) return;
  }
  if( c_ack ) frames_done++;
  BARRIER();
  committed = false;
}

/* core 1 alive (counts vblanks) and core 0 waiting: finish the frame now */
static volatile uint32_t vblanks;
static volatile bool     rush;

void __not_in_flash_func(gfx_vblank)(void){
  vblanks++;
  cpal_refresh();                       /* (the terminal palette may change) */
  if( committed ) run_committed( !rush );
}

/* ------------------------------------------------------------------------
   Core 0 side
   ------------------------------------------------------------------------ */
/* Pending frame drawn. The frame is only ever executed by core 1 while it
   runs: after one vblank of waiting, core 1 is asked to finish it in the next
   vblank without the time budget (rush). Core 0 executes the frame itself
   only when no vblank comes for WAIT_TIMEOUT_US (core 1 stopped): the two
   cores never draw the same frame at the same time. */
static void wait_idle(void){
#ifdef VT_TARGET
  if( committed ){
    const uint32_t v0 = vblanks;
    uint32_t seen = v0, t0 = NOW_US();
    while( committed ){
      const uint32_t v = vblanks, now = NOW_US();
      if( v != seen ){ seen = v; t0 = now; if( v != v0 ) rush = true; }
      else if( now - t0 > WAIT_TIMEOUT_US ){ run_committed( false ); break; }
    }
    rush = false;
  }
#else
  if( committed ) run_committed( false );
#endif
  BARRIER();
}

static void commit( bool ack ){
  wait_idle();
  c_len = open_len;
  c_pos = 0;
  c_ack = ack;
  open_idx ^= 1;                              /* the filled buffer is handed  */
  open_len = 0;
  BARRIER();
  committed = true;
#ifndef VT_TARGET
  run_committed( false );                     /* host: no core 1              */
#endif
}

void gfx_task(void){
  while( frames_sent != frames_done ){
    uint8_t r[2] = { GFX_EV_FRAME, (uint8_t)frames_sent++ };
    gfx_hook_reply( r, 2 );
  }
}

bool gfx_keyboard_raw(void){ return kbd_raw; }

void gfx_reset(void){
  wait_idle();
  in_frame = false;
  open_len = 0;
  for( int r=0; r<TERM_ROWS; r++ ) gfx_row_mode[r] = GFX_ROW_TEXT;
  gfx_scroll = 0;
  gfx_hscroll = 0;
  gfx_hflags = 0;
  memset( gfx_hline, 0, sizeof gfx_hline );
  memset( cb_set, 0, sizeof cb_set );
  cband_sort();
  memset( gfx_bitmap, 0, sizeof gfx_bitmap );
  fill_attr( 0, 0, TERM_COLS, GFX_ATTR_ROWS, 15, 0 );
  memset( pats, 0, sizeof pats );
  memset( planes, 0, sizeof planes );
  csp_clear();
  memset( cimgs, 0, sizeof cimgs );
  cpool_used = 0;
  for( int i=0; i<16; i++ ) cpal[0][i] = cpal[1][i] = cpal[2][i] = cpal[3][i] = (uint8_t)i;
  cpal_refresh();
  rec_len = 0;
  rec_on = false;
  pool_used = 0;
  for( int b=0; b<GFX_TILE_BANKS; b++ ) memcpy( gfx_tiles[b], glyph_rows, sizeof gfx_tiles[b] );
  kbd_raw = false;
  cur = NULL;
}

void gfx_init(void){
  frames_done = frames_sent = 0;
  committed = false;
  gfx_reset();
}

/* a complete packet without data stream */
static void dispatch(void){
  const uint8_t *p = pkt;
  if( cur->flags & F_BATCH ){
    if( in_frame ){
      if( open_len + pkt_len > GFX_BATCH_SIZE ){       /* overflow: draw now  */
        wait_idle();
        for( uint32_t i=0; i<open_len; ) i += exec_op( batch[open_idx] + i );
        open_len = 0;
      }
      memcpy( batch[open_idx] + open_len, p, pkt_len );
      open_len += pkt_len;
    } else {
      wait_idle();
      exec_op( p );
    }
    return;
  }
  switch( p[0] ){
    case '[': in_frame = true; break;
    case ']': commit( p[1] != 0 ); in_frame = false; break;
    case 'K': kbd_raw = p[1] != 0; break;
    case 'R': gfx_reset(); break;
    case 'Q': {
      static const uint8_t q[3] = { GFX_EV_QUERY, 'G', GFX_VERSION };
      gfx_hook_reply( q, 3 );
      break;
    }
    case 'F':
      wait_idle();
      paint( s16( p+1 ), s16( p+3 ), p[5], p[6] );
      break;
    case '?': {
      wait_idle();
      int x = s16( p+1 ), y = s16( p+3 );
      uint8_t r[4] = { GFX_EV_QUERY, 'P', 0, 0 };
      if( (unsigned)x < GFX_W && (unsigned)y < GFX_H ){
        cell_t a = gfx_attr[y >> 3][x >> 3];
        r[2] = pixel( x, y ) ? 1 : 0;
        r[3] = r[2] ? CELL_FG(a) : CELL_BG(a);
      } else r[2] = 0xFF;
      gfx_hook_reply( r, 4 );
      break;
    }
    default: break;
  }
}

/* the packets whose data go with them into the frame */
static inline bool keeps_data( uint8_t op ){
  return op == 'G' || op == 'J' || op == 'h';
}

/* header complete: start the data stream, or dispatch */
static bool header_done(void){
  const uint8_t *p = pkt;
  dst = NULL; dst_pos = 0; dst_size = 0;
  switch( p[0] ){
    case 'G':
      data_left = p[5];
      break;
    case 'J':
      data_left = 2u * p[7];
      break;
    case 'h':
      data_left = 2u * p[3];
      break;
    case 'D': {
      uint8_t id = p[1], w = p[2], h = p[3];
      data_left = (uint32_t)w * h;
      wait_idle();
      pattern_t *pt = &pats[id];
      pt->w = pt->h = 0;
      if( w < 1 || w > GFX_PAT_MAX_W || h < 1 || h > GFX_PAT_MAX_H ) break;
      uint32_t size = data_left;
      if( pt->cap < size ){
        if( pool_used + size > GFX_POOL_SIZE ) break;   /* pool full: ignored */
        pt->off = (uint16_t)pool_used;
        pt->cap = (uint16_t)size;
        pool_used += size;
      }
      dst = pool + pt->off;
      dst_size = size;
      pt->w = w; pt->h = h;
      break;
    }
    case 'I': {
      uint8_t id = p[1], w = p[2], h = p[3];
      data_left = (uint32_t)((w + 1) / 2) * h;
      wait_idle();
      if( id >= GFX_CIMAGES ) break;
      cimage_t *im = &cimgs[id];
      im->w = 0;
      if( !w || !h ) break;
      uint32_t size = data_left;
      if( im->cap < size ){
        if( cpool_used + size > GFX_CPOOL_SIZE ) break;   /* memory full: ignored */
        im->off = (uint16_t)cpool_used;
        im->cap = (uint16_t)size;
        cpool_used += size;
      }
      dst = cpool + im->off;
      dst_size = size;
      im->w = w; im->h = h;
      im->sxs = (uint8_t)(p[4] & 3);             /* scale: 1 << bits 0-1 */
      im->sys = (uint8_t)((p[4] >> 4) & 3);      /*        1 << bits 4-5 */
      break;
    }
    case 'L': {
      uint32_t off = u16( p+1 );
      data_left = u16( p+3 );
      wait_idle();
      if( off < sizeof gfx_bitmap ){
        dst = &gfx_bitmap[0][0] + off;
        dst_size = (uint32_t)sizeof gfx_bitmap - off;
      }
      break;
    }
    case 'T':
      t_bank = p[1]; t_first = p[2];
      data_left = (p[3] ? p[3] : 256) * (uint32_t)GLYPH_H;
      wait_idle();
      break;
    default:
      dispatch();
      return false;
  }
  if( !data_left ){ if( keeps_data( p[0] ) ) dispatch(); return false; }
  in_data = true;
  return true;
}

static void data_byte( uint8_t c ){
  switch( pkt[0] ){
    case 'G': case 'J': case 'h':
      pkt[pkt_len++] = c;
      break;
    case 'T': {
      uint32_t g = t_first + dst_pos / GLYPH_H;
      if( t_bank < GFX_TILE_BANKS && g < 256 ) gfx_tiles[t_bank][dst_pos % GLYPH_H][g] = c;
      dst_pos++;
      break;
    }
    default:                                          /* D L                 */
      if( dst && dst_pos < dst_size ) dst[dst_pos] = c;
      dst_pos++;
      break;
  }
}

int gfx_begin( uint8_t c ){
  cur = NULL;
  for( unsigned i=0; i<sizeof ops/sizeof ops[0]; i++ )
    if( ops[i].op == (char)c ){ cur = &ops[i]; break; }
  if( !cur ) return 0;
  pkt[0] = c;
  pkt_len = 1;
  pkt_need = 1u + cur->hdr;
  in_data = false;
  if( pkt_len == pkt_need ) return header_done() ? 2 : 1;
  return 2;
}

bool gfx_feed( uint8_t c ){
  if( !cur ) return false;
  if( in_data ){
    data_byte( c );
    if( --data_left ) return true;
    in_data = false;
    if( keeps_data( pkt[0] ) ) dispatch();
    return false;
  }
  pkt[pkt_len++] = c;
  if( pkt_len < pkt_need ) return true;
  return header_done();
}
