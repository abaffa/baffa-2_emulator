/* ==========================================================================
   gfx.c - graphics extension (see gfx.h and docs/VT_COMMANDS.md)

   Packets: "ESC _ op header [data]". Multi-byte numbers are little endian.

     op  header bytes             data          frame-buffered
     M   r0 r1 mode               -             yes   row display modes
     V   lo hi                    -             yes   bitmap vertical scroll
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
   If both buffers are in use, core 0 waits (at most one frame); this paces a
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
#define WAIT_TIMEOUT_US  100000       /* core 1 not running: do it on core 0 */

uint8_t  gfx_bitmap[GFX_H][GFX_BPL];
cell_t   gfx_attr[GFX_ATTR_ROWS][TERM_COLS];
uint8_t  gfx_tiles[GFX_TILE_BANKS][GLYPH_H][256];
volatile uint8_t  gfx_row_mode[TERM_ROWS];
volatile uint16_t gfx_scroll;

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

/* paint: stack of seeds */
#define FILL_STACK 2048
static int16_t   fstack[FILL_STACK][2];

/* --- packet parser ------------------------------------------------------- */
enum { F_BATCH = 1, F_DATA = 2 };
typedef struct { char op; uint8_t hdr; uint8_t flags; } opdef_t;
static const opdef_t ops[] = {
  { 'M', 3, F_BATCH }, { 'V', 2, F_BATCH }, { 'C', 3, F_BATCH }, { 'A', 6, F_BATCH },
  { 'X', 5, F_BATCH }, { 'O', 5, F_BATCH }, { 'E', 5, F_BATCH }, { 'W', 5, F_BATCH },
  { 'G', 5, F_BATCH | F_DATA },
  { 'D', 3, F_DATA }, { 'L', 4, F_DATA }, { 'T', 3, F_DATA },
  { 'P', 6, F_BATCH }, { 'N', 10, F_BATCH }, { 'Z', 18, F_BATCH }, { 'S', 6, F_BATCH },
  { 'F', 6, 0 }, { '?', 4, 0 },
  { '[', 0, 0 }, { ']', 1, 0 }, { 'K', 1, 0 }, { 'R', 0, 0 }, { 'Q', 0, 0 },
};

static const opdef_t *cur;
static uint8_t   pkt[6 + 255];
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

static void __not_in_flash_func(blit)( uint8_t op, const pattern_t *p, int x, int y ){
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

static void __not_in_flash_func(plot)( int x, int y, uint8_t mode, uint8_t c ){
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

static inline bool pixel( int x, int y ){
  return (gfx_bitmap[y][x >> 3] << (x & 7)) & 0x80;
}

static void __not_in_flash_func(hline)( int x0, int x1, int y, uint8_t mode, uint8_t c ){
  if( x0 > x1 ){ int t = x0; x0 = x1; x1 = t; }
  if( (unsigned)y >= GFX_H || x1 < 0 || x0 >= GFX_W ) return;
  if( x0 < 0 ) x0 = 0;
  if( x1 >= GFX_W ) x1 = GFX_W - 1;
  for( int x=x0; x<=x1; x++ ) plot( x, y, mode, c );
}

static void __not_in_flash_func(line)( int x0, int y0, int x1, int y1, uint8_t mode, uint8_t c ){
  int dx = x1 > x0 ? x1 - x0 : x0 - x1, sx = x0 < x1 ? 1 : -1;
  int dy = y1 > y0 ? y0 - y1 : y1 - y0, sy = y0 < y1 ? 1 : -1;
  int err = dx + dy;
  for( ;; ){
    plot( x0, y0, mode, c );
    if( x0 == x1 && y0 == y1 ) break;
    int e2 = 2 * err;
    if( e2 >= dy ){ err += dy; x0 += sx; }
    if( e2 <= dx ){ err += dx; y0 += sy; }
  }
}

static void __not_in_flash_func(box)( int x0, int y0, int x1, int y1, uint8_t mode, uint8_t c ){
  if( y0 > y1 ){ int t = y0; y0 = y1; y1 = t; }
  if( mode & DM_FILL ){
    if( y0 < 0 ) y0 = 0;
    if( y1 >= GFX_H ) y1 = GFX_H - 1;
    for( int y=y0; y<=y1; y++ ) hline( x0, x1, y, mode, c );
    return;
  }
  hline( x0, x1, y0, mode, c );                     /* each pixel once (XOR) */
  if( y1 != y0 ) hline( x0, x1, y1, mode, c );
  for( int y=y0+1; y<y1; y++ ){
    plot( x0, y, mode, c );
    if( x1 != x0 ) plot( x1, y, mode, c );
  }
}

/* arc test: P = (px, py) with y up, arc counter-clockwise from S to E */
static int32_t arc_s[2], arc_e[2];
static bool __not_in_flash_func(in_arc)( int px, int py ){
  int64_t cse = (int64_t)arc_s[0] * arc_e[1] - (int64_t)arc_s[1] * arc_e[0];
  int64_t csp = (int64_t)arc_s[0] * py - (int64_t)arc_s[1] * px;
  int64_t cpe = (int64_t)px * arc_e[1] - (int64_t)py * arc_e[0];
  if( cse == 0 && (int64_t)arc_s[0] * arc_e[0] + (int64_t)arc_s[1] * arc_e[1] > 0 ) return true;
  if( cse >= 0 ) return csp >= 0 && cpe >= 0;       /* up to 180 degrees  */
  return !(csp < 0 && cpe < 0);                      /* more than 180      */
}

static void __not_in_flash_func(plot4)( int cx, int cy, int dx, int dy, uint8_t mode, uint8_t c ){
  const int pts[4][2] = { { dx, dy }, { -dx, dy }, { dx, -dy }, { -dx, -dy } };
  const int n = (dx && dy) ? 4 : (dx || dy) ? 2 : 1; /* no point twice (XOR) */
  for( int i=0; i<n; i++ ){
    int px = pts[i][0], py = pts[i][1];
    if( !dx && i == 1 ){ px = 0; py = -dy; }
    if( (mode & DM_ARC) && !in_arc( px, -py ) ) continue;
    plot( cx + px, cy + py, mode, c );
  }
}

/* midpoint ellipse */
static void __not_in_flash_func(ellipse)( int cx, int cy, int rx, int ry, uint8_t mode, uint8_t c ){
  if( rx < 0 || ry < 0 ) return;
  if( rx > 4095 ) rx = 4095;
  if( ry > 4095 ) ry = 4095;
  if( !rx || !ry ){                                  /* flat: a line     */
    for( int d=0; d<=rx; d++ ) plot4( cx, cy, d, 0, mode, c );
    for( int d=1; d<=ry; d++ ) plot4( cx, cy, 0, d, mode, c );
    return;
  }
  int64_t a2 = (int64_t)rx * rx, b2 = (int64_t)ry * ry;
  int x = 0, y = ry;
  int64_t px = 0, py = 2 * a2 * y;
  int64_t p = b2 - a2 * ry + a2 / 4;
  while( px < py ){                                  /* region 1 */
    plot4( cx, cy, x, y, mode, c );
    x++; px += 2 * b2;
    if( p < 0 ) p += b2 + px;
    else { y--; py -= 2 * a2; p += b2 + px - py; }
  }
  p = b2 * (2 * (int64_t)x + 1) * (2 * (int64_t)x + 1) / 4 + a2 * ((int64_t)y - 1) * ((int64_t)y - 1) - a2 * b2;
  while( y >= 0 ){                                   /* region 2 */
    plot4( cx, cy, x, y, mode, c );
    y--; py -= 2 * a2;
    if( p > 0 ) p += a2 - py;
    else { x++; px += 2 * b2; p += a2 - py + px; }
  }
}

static void __not_in_flash_func(circle)( const uint8_t *p ){
  int cx = s16( p+1 ), cy = s16( p+3 ), r = s16( p+5 );
  unsigned asp = u16( p+7 );                         /* 8.8: ry / rx      */
  uint8_t mode = p[9], c = p[10];
  arc_s[0] = s16( p+11 ); arc_s[1] = s16( p+13 );
  arc_e[0] = s16( p+15 ); arc_e[1] = s16( p+17 );
  if( r < 0 ) return;
  int rx = r, ry = r;
  if( asp < 256 ) ry = (int)(((int32_t)r * asp + 128) >> 8);
  else if( asp > 256 ) rx = (int)(((int32_t)r * 256 + asp / 2) / asp);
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
    for( int i=xl; i<=xr; i++ ) plot( i, y, mode, c );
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

static void __not_in_flash_func(sprite_plane)( const uint8_t *p ){
  if( p[1] >= GFX_PLANES ) return;
  plane_t *pl = &planes[p[1]];
  if( pl->on ) blit( 'X', &pats[pl->pat], pl->x, pl->y );
  pl->on = p[2] != 0xFF;
  pl->pat = p[2]; pl->x = s16( p+3 ); pl->y = s16( p+5 );
  if( pl->on ) blit( 'X', &pats[pl->pat], pl->x, pl->y );
}

/* executes one packet, returns its length */
static uint32_t __not_in_flash_func(exec_op)( const uint8_t *p ){
  switch( p[0] ){
    case 'M':
      if( p[3] < GFX_ROW_MODES )
        for( int r=p[1]; r<=p[2] && r<TERM_ROWS; r++ ) gfx_row_mode[r] = p[3];
      return 4;
    case 'V':
      gfx_scroll = (uint16_t)wrap_h( u16( p+1 ) );
      return 3;
    case 'C': {
      uint32_t pat = p[1] * 0x01010101u;
      for( int i=0; i<GFX_PLANES; i++ ) planes[i].on = 0;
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
    case 'P':
      plot( s16( p+1 ), s16( p+3 ), p[5], p[6] );
      return 7;
    case 'N':
      if( p[9] & (DM_BOX | DM_FILL) ) box( s16( p+1 ), s16( p+3 ), s16( p+5 ), s16( p+7 ), p[9], p[10] );
      else line( s16( p+1 ), s16( p+3 ), s16( p+5 ), s16( p+7 ), p[9], p[10] );
      return 11;
    case 'Z':
      circle( p );
      return 19;
    case 'S':
      sprite_plane( p );
      return 7;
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

void __not_in_flash_func(gfx_vblank)(void){
  if( committed ) run_committed( true );
}

/* ------------------------------------------------------------------------
   Core 0 side
   ------------------------------------------------------------------------ */
static void wait_idle(void){                  /* pending frame drawn          */
#ifdef VT_TARGET
  const uint32_t t0 = NOW_US();
  while( committed )
    if( NOW_US() - t0 > WAIT_TIMEOUT_US ){ run_committed( false ); break; }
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
  memset( gfx_bitmap, 0, sizeof gfx_bitmap );
  fill_attr( 0, 0, TERM_COLS, GFX_ATTR_ROWS, 15, 0 );
  memset( pats, 0, sizeof pats );
  memset( planes, 0, sizeof planes );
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

/* header complete: start the data stream, or dispatch */
static bool header_done(void){
  const uint8_t *p = pkt;
  dst = NULL; dst_pos = 0; dst_size = 0;
  switch( p[0] ){
    case 'G':
      data_left = p[5];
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
  if( !data_left ){ if( p[0] == 'G' ) dispatch(); return false; }
  in_data = true;
  return true;
}

static void data_byte( uint8_t c ){
  switch( pkt[0] ){
    case 'G':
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
    if( pkt[0] == 'G' ) dispatch();
    return false;
  }
  pkt[pkt_len++] = c;
  if( pkt_len < pkt_need ) return true;
  return header_done();
}
