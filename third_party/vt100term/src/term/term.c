/* ==========================================================================
   term.c - VT100 / VT52 / ANSI terminal emulation

   Parser: state machine after the DEC ANSI parser (vt100.net/emu/dec_ansi_
   parser). C0 controls are executed inside escape sequences like on a real
   VT100, CAN/SUB abort a sequence, OSC/DCS/APC/PM strings are swallowed.
   The list of supported sequences is in docs/VT_COMMANDS.md.
   ========================================================================== */
#include <string.h>
#include <stdio.h>
#include "term.h"
#include "screen.h"
#include "charset.h"
#include "../video/render.h"
#include "../video/palette.h"
#include "../video/fonts.h"
#include "../gfx/gfx.h"

#define MAX_PARAMS 16
#define MAX_INTER   2

/* SGR rendition flags kept in the state (only the CELL_xxx ones reach cells) */
#define R_INVERSE  0x08
#define R_CONCEAL  0x10

enum {  /* parser states */
  S_GROUND, S_ESC, S_ESC_INTER, S_CSI_PARAM, S_CSI_INTER, S_CSI_IGNORE,
  S_STRING, S_STRING_ESC, S_VT52_ROW, S_VT52_COL, S_GFX_OP, S_GFX
};

typedef struct {                /* everything saved by DECSC */
  int16_t x, y;
  uint8_t fg, bg, flags;        /* SGR: requested colours + CELL_xxx | R_xxx */
  bool    bold, dim;
  uint8_t g[2];                 /* designators of G0 / G1                    */
  uint8_t gl;                   /* 0 = G0 invoked (SI), 1 = G1 (SO)          */
  bool    origin;               /* DECOM                                      */
  bool    wrap_pending;         /* VT100 deferred auto-wrap                   */
} cursor_t;

typedef struct {
  cursor_t c;
  cursor_t saved[2];            /* DECSC of the main and alternate pages     */
  int16_t  top, bot;            /* scroll region (DECSTBM)                   */
  bool     autowrap, insert, newline, app_cursor, app_keypad, vt52;
  bool     cursor_visible, cursor_blink;
  uint8_t  cursor_shape;
  bool     tabs[TERM_COLS];
  uint8_t  last_char;           /* REP */
  bool     has_last_char;
  bool     reverse;             /* DECSCNM */
} state_t;

static state_t T;

/* parser */
static uint8_t pstate = S_GROUND;
static int     params[MAX_PARAMS];
static int     nparams;
static uint8_t priv;            /* private marker '<' '=' '>' '?' or 0 */
static uint8_t inter[MAX_INTER];
static int     ninter;
static uint8_t vt52_row;

/* local UI */
static state_t ui_saved;
static bool    ui_reset_pending;

/* blinking */
static volatile bool activity;

/* ------------------------------------------------------------------------
   Helpers
   ------------------------------------------------------------------------ */
static inline int clampi( int v, int lo, int hi ){ return v < lo ? lo : v > hi ? hi : v; }
static inline int P( int i, int def ){ return (i < nparams && params[i] > 0) ? params[i] : def; }
static inline int P0( int i ){ return i < nparams ? params[i] : 0; }

static uint8_t effective_fg(void){
  uint8_t fg = T.c.fg;
  if( T.c.bold && fg < 8 ) fg += 8;                        /* bold = bright */
  if( T.c.dim ) fg = (fg >= 8 && fg < 16) ? fg - 8 : (fg == 7 ? 8 : fg);
  return fg;
}

/* erased cells take the current background (BCE, like xterm/linux) */
static inline cell_t blank(void){ return CELL( ' ', COLOR_DEFAULT_FG, T.c.bg, 0 ); }

static void publish(void){        /* cursor -> renderer */
  video_state.cx = T.c.x;
  video_state.cy = T.c.y;
  video_state.cursor_shape = T.cursor_shape;
  video_state.reverse = T.reverse;
}

/* ------------------------------------------------------------------------
   Cursor movements
   ------------------------------------------------------------------------ */
static void line_feed(void){                 /* IND */
  if( T.c.y == T.bot )        screen_scroll_up( T.top, T.bot, 1, blank() );
  else if( T.c.y < TERM_ROWS-1 ) T.c.y++;
}

static void reverse_line_feed(void){         /* RI */
  if( T.c.y == T.top )   screen_scroll_down( T.top, T.bot, 1, blank() );
  else if( T.c.y > 0 )   T.c.y--;
}

static void goto_xy( int x, int y ){         /* 0 based, DECOM aware */
  T.c.wrap_pending = false;
  T.c.x = clampi( x, 0, TERM_COLS-1 );
  T.c.y = T.c.origin ? clampi( y + T.top, T.top, T.bot ) : clampi( y, 0, TERM_ROWS-1 );
}

static void move_rows( int n ){              /* CUU (<0) / CUD (>0), stop at margins */
  T.c.wrap_pending = false;
  if( n < 0 ) T.c.y = clampi( T.c.y + n, T.c.y >= T.top ? T.top : 0, TERM_ROWS-1 );
  else        T.c.y = clampi( T.c.y + n, 0, T.c.y <= T.bot ? T.bot : TERM_ROWS-1 );
}

static void move_cols( int n ){
  T.c.wrap_pending = false;
  T.c.x = clampi( T.c.x + n, 0, TERM_COLS-1 );
}

static void tab_forward( int n ){
  T.c.wrap_pending = false;
  while( n-- > 0 && T.c.x < TERM_COLS-1 ){
    int x = T.c.x + 1;
    while( x < TERM_COLS-1 && !T.tabs[x] ) x++;
    T.c.x = x;
  }
}

static void tab_backward( int n ){
  T.c.wrap_pending = false;
  while( n-- > 0 && T.c.x > 0 ){
    int x = T.c.x - 1;
    while( x > 0 && !T.tabs[x] ) x--;
    T.c.x = x;
  }
}

/* ------------------------------------------------------------------------
   Erase / insert / delete
   ------------------------------------------------------------------------ */
static void erase_display( int mode ){
  switch( mode ){
    case 0: screen_fill( T.c.y, T.c.x, TERM_COLS-1, blank() );
            if( T.c.y < TERM_ROWS-1 ) screen_fill_rows( T.c.y + 1, TERM_ROWS-1, blank() );
            break;
    case 1: screen_fill( T.c.y, 0, T.c.x, blank() );
            if( T.c.y > 0 ) screen_fill_rows( 0, T.c.y - 1, blank() );
            break;
    case 2:
    case 3: screen_fill_rows( 0, TERM_ROWS-1, blank() );
            goto_xy( 0, 0 );       /* like ANSI.SYS: also homes the cursor */
            break;
  }
}

static void erase_line( int mode ){
  switch( mode ){
    case 0: screen_fill( T.c.y, T.c.x, TERM_COLS-1, blank() ); break;
    case 1: screen_fill( T.c.y, 0, T.c.x, blank() ); break;
    case 2: screen_fill( T.c.y, 0, TERM_COLS-1, blank() ); break;
  }
}

static void insert_delete_lines( int n, bool insert ){   /* IL / DL */
  if( T.c.y < T.top || T.c.y > T.bot ) return;
  if( insert ) screen_scroll_down( T.c.y, T.bot, n, blank() );
  else         screen_scroll_up( T.c.y, T.bot, n, blank() );
  T.c.x = 0;
  T.c.wrap_pending = false;
}

/* ------------------------------------------------------------------------
   Printing
   ------------------------------------------------------------------------ */
static void print( uint8_t ch ){
  bool inv;
  uint8_t glyph = charset_map( ch, T.c.g[T.c.gl], term_hook_font(), &inv );

  if( T.c.wrap_pending ){
    T.c.wrap_pending = false;
    if( T.autowrap ){ T.c.x = 0; line_feed(); }
  }
  if( T.insert ) screen_insert_cells( T.c.y, T.c.x, 1, blank() );

  uint8_t fg = effective_fg(), bg = T.c.bg;
  if( ((T.c.flags & R_INVERSE) != 0) != inv ){ uint8_t t = fg; fg = bg; bg = t; }
  if( T.c.flags & R_CONCEAL ) glyph = ' ';
  screen_row( T.c.y )[T.c.x] = CELL( glyph, fg, bg, T.c.flags & CELL_FLAGS_MASK );

  if( T.c.x < TERM_COLS-1 ) T.c.x++;
  else if( T.autowrap )     T.c.wrap_pending = true;

  T.last_char = ch;
  T.has_last_char = true;
}

/* ------------------------------------------------------------------------
   State
   ------------------------------------------------------------------------ */
static void default_cursor( cursor_t *c ){
  memset( c, 0, sizeof(*c) );
  c->fg = COLOR_DEFAULT_FG; c->bg = COLOR_DEFAULT_BG;
  c->g[0] = c->g[1] = 'B';
}

static void sgr_reset(void){
  T.c.fg = COLOR_DEFAULT_FG; T.c.bg = COLOR_DEFAULT_BG;
  T.c.flags = 0; T.c.bold = T.c.dim = false;
}

static void set_cursor_style( int style ){
  /* DECSCUSR 0 = default (blinking underline), 1/2 block,
     3/4 underline, 5/6 bar; odd values blink */
  T.cursor_shape = (style == 1 || style == 2) ? CURSOR_BLOCK
                 : (style == 5 || style == 6) ? CURSOR_BAR : CURSOR_UNDERLINE;
  T.cursor_blink = (style == 0) || (style & 1);
}

static void save_cursor(void){    T.saved[screen_page()] = T.c; }
static void restore_cursor(void){ T.c = T.saved[screen_page()]; }

static void select_page( bool alternate, bool clear ){
  if( alternate && clear ) screen_fill_page( 1, blank() );
  screen_select_page( alternate ? 1 : 0 );
}

static void soft_reset(void){     /* DECSTR */
  T.insert = T.c.origin = T.app_cursor = T.app_keypad = false;
  T.autowrap = T.cursor_visible = true;
  T.top = 0; T.bot = TERM_ROWS-1;
  sgr_reset();
  T.c.g[0] = T.c.g[1] = 'B'; T.c.gl = 0;
  default_cursor( &T.saved[0] );
  default_cursor( &T.saved[1] );
}

void term_reset(void){
  memset( &T, 0, sizeof(T) );
  default_cursor( &T.c );
  default_cursor( &T.saved[0] );
  default_cursor( &T.saved[1] );
  T.top = 0; T.bot = TERM_ROWS-1;
  T.autowrap = T.cursor_visible = true;
  set_cursor_style( 0 );
  for( int i=8; i<TERM_COLS; i+=8 ) T.tabs[i] = true;
  pstate = S_GROUND;
  screen_fill_page( 0, blank() );
  screen_fill_page( 1, blank() );
  screen_select_page( 0 );
  gfx_reset();
  publish();
}

void term_init(void){
  screen_init();
  term_reset();
}

/* ------------------------------------------------------------------------
   SGR
   ------------------------------------------------------------------------ */
static void sgr(void){
  if( nparams == 0 ){ sgr_reset(); return; }
  for( int i=0; i<nparams; i++ ){
    int p = params[i];
    if( p >= 30 && p <= 37 )        { T.c.fg = (uint8_t)(p - 30);      continue; }
    if( p >= 40 && p <= 47 )        { T.c.bg = (uint8_t)(p - 40);      continue; }
    if( p >= 90 && p <= 97 )        { T.c.fg = (uint8_t)(p - 90 + 8);  continue; }
    if( p >= 100 && p <= 107 )      { T.c.bg = (uint8_t)(p - 100 + 8); continue; }
    switch( p ){
      case 0:  sgr_reset(); break;
      case 1:  T.c.bold = true; break;
      case 2:  T.c.dim = true; break;
      case 4: case 21: T.c.flags |= CELL_UNDERLINE; break;
      case 5: case 6:  T.c.flags |= CELL_BLINK; break;
      case 7:  T.c.flags |= R_INVERSE; break;
      case 8:  T.c.flags |= R_CONCEAL; break;
      case 9:  T.c.flags |= CELL_STRIKE; break;
      case 22: T.c.bold = T.c.dim = false; break;
      case 24: T.c.flags &= ~CELL_UNDERLINE; break;
      case 25: T.c.flags &= ~CELL_BLINK; break;
      case 27: T.c.flags &= ~R_INVERSE; break;
      case 28: T.c.flags &= ~R_CONCEAL; break;
      case 29: T.c.flags &= ~CELL_STRIKE; break;
      case 39: T.c.fg = COLOR_DEFAULT_FG; break;
      case 49: T.c.bg = COLOR_DEFAULT_BG; break;
      case 38: case 48: {
        int col = -1;
        if( i+2 < nparams && params[i+1] == 5 ){
          col = params[i+2] & 0xFF; i += 2;
        } else if( i+4 < nparams && params[i+1] == 2 ){
          col = palette_nearest( (uint8_t)clampi(params[i+2],0,255), (uint8_t)clampi(params[i+3],0,255),
                                 (uint8_t)clampi(params[i+4],0,255) );
          i += 4;
        } else
          i = nparams;                     /* malformed: ignore the rest */
        if( col >= 0 ){ if( p == 38 ) T.c.fg = (uint8_t)col; else T.c.bg = (uint8_t)col; }
        break;
      }
      default: break;                      /* italic, fonts, ... ignored */
    }
  }
}

/* ------------------------------------------------------------------------
   SM / RM
   ------------------------------------------------------------------------ */
static void set_modes( bool on ){
  int n = nparams ? nparams : 1;
  for( int i=0; i<n; i++ ){
    int m = P0( i );
    if( priv == '?' ){
      switch( m ){
        case 1:  T.app_cursor = on; break;                      /* DECCKM  */
        case 2:  if( !on ) T.vt52 = true; break;                /* DECANM  */
        case 3:  screen_fill_rows( 0, TERM_ROWS-1, blank() );   /* DECCOLM */
                 T.top = 0; T.bot = TERM_ROWS-1; goto_xy( 0, 0 ); break;
        case 5:  T.reverse = on; break;                         /* DECSCNM */
        case 6:  T.c.origin = on; goto_xy( 0, 0 ); break;       /* DECOM   */
        case 7:  T.autowrap = on; if( !on ) T.c.wrap_pending = false; break;
        case 9:  term_reset(); return;    /* extension: "24/36 lines" = reset */
        case 12: T.cursor_blink = on; break;
        case 25: case 50: T.cursor_visible = on; break;
        case 47:   select_page( on, false ); break;
        case 1047: if( !on && screen_page() ) screen_fill_page( 1, blank() );
                   select_page( on, false ); break;
        case 1048: if( on ) save_cursor(); else restore_cursor(); break;
        case 1049: if( on ){ save_cursor(); select_page( true, true ); }
                   else    { select_page( false, false ); restore_cursor(); }
                   break;
        default: break;                   /* mouse, bracketed paste... ignored */
      }
    } else if( priv == 0 ){
      if( m == 4 )  T.insert = on;        /* IRM */
      if( m == 20 ) T.newline = on;       /* LNM */
    }
  }
}

/* ------------------------------------------------------------------------
   Dispatch
   ------------------------------------------------------------------------ */
static void reply2( const char *fmt, int a, int b ){
  char s[40];
  snprintf( s, sizeof s, fmt, a, b );
  term_hook_reply( s );
}

static void csi_dispatch( uint8_t f ){
  uint8_t i0 = ninter ? inter[0] : 0;
  int n;

  if( T.vt52 ){                               /* extension: ESC [ Z in VT52 */
    if( f == 'Z' ) term_hook_reply( "\033[/Z" );
    return;
  }
  if( i0 == ' ' ){ if( f == 'q' ) set_cursor_style( P0(0) ); return; }   /* DECSCUSR */
  if( i0 == '!' ){ if( f == 'p' ) soft_reset(); return; }                /* DECSTR   */
  if( i0 ) return;

  switch( f ){
    case '@': screen_insert_cells( T.c.y, T.c.x, P(0,1), blank() ); break;  /* ICH */
    case 'A': move_rows( -P(0,1) ); break;                                  /* CUU */
    case 'B': case 'e': move_rows( P(0,1) ); break;                         /* CUD VPR */
    case 'C': case 'a': move_cols( P(0,1) ); break;                         /* CUF HPR */
    case 'D': move_cols( -P(0,1) ); break;                                  /* CUB */
    case 'E': move_rows( P(0,1) );  T.c.x = 0; break;                       /* CNL */
    case 'F': move_rows( -P(0,1) ); T.c.x = 0; break;                       /* CPL */
    case 'G': case '`': T.c.wrap_pending = false;                           /* CHA HPA */
              T.c.x = clampi( P(0,1) - 1, 0, TERM_COLS-1 ); break;
    case 'H': case 'f': goto_xy( P(1,1) - 1, P(0,1) - 1 ); break;           /* CUP HVP */
    case 'I': tab_forward( P(0,1) ); break;                                 /* CHT */
    case 'J': erase_display( P0(0) ); break;                                /* ED  */
    case 'K': erase_line( P0(0) ); break;                                   /* EL  */
    case 'L': insert_delete_lines( P(0,1), true ); break;                   /* IL  */
    case 'M': insert_delete_lines( P(0,1), false ); break;                  /* DL  */
    case 'P': screen_delete_cells( T.c.y, T.c.x, P(0,1), blank() ); break;  /* DCH */
    case 'S': if( !priv ) screen_scroll_up( T.top, T.bot, P(0,1), blank() ); break;   /* SU */
    case 'T': if( !priv ) screen_scroll_down( T.top, T.bot, P(0,1), blank() ); break; /* SD */
    case 'X': screen_fill( T.c.y, T.c.x, T.c.x + P(0,1) - 1, blank() ); break;        /* ECH */
    case 'Z': tab_backward( P(0,1) ); break;                                /* CBT */
    case 'b':                                                               /* REP */
      if( T.has_last_char ){
        n = clampi( P(0,1), 1, TERM_COLS * TERM_ROWS );
        while( n-- ) print( T.last_char );
      }
      break;
    case 'c':                                                               /* DA  */
      if( priv == '>' )                    term_hook_reply( "\033[>0;10;0c" );
      else if( priv == 0 && P0(0) == 0 )   term_hook_reply( "\033[?1;2c" );
      break;
    case 'd':                                                               /* VPA */
      goto_xy( T.c.x, P(0,1) - 1 ); break;
    case 'g':                                                               /* TBC */
      if( P0(0) == 0 ) T.tabs[T.c.x] = false;
      else if( P0(0) == 3 ) memset( T.tabs, 0, sizeof(T.tabs) );
      break;
    case 'h': set_modes( true ); break;                                     /* SM  */
    case 'l': set_modes( false ); break;                                    /* RM  */
    case 'm': if( !priv ) sgr(); break;                                     /* SGR */
    case 'n':                                                               /* DSR */
      if( P0(0) == 5 ) term_hook_reply( "\033[0n" );
      else if( P0(0) == 6 )
        reply2( priv == '?' ? "\033[?%d;%dR" : "\033[%d;%dR",
                T.c.y + 1 - (T.c.origin ? T.top : 0), T.c.x + 1 );
      break;
    case 'r':                                                               /* DECSTBM */
      if( !priv ){
        int top = P(0,1) - 1, bot = clampi( P(1,TERM_ROWS) - 1, 0, TERM_ROWS-1 );
        if( top < bot ){ T.top = (int16_t)top; T.bot = (int16_t)bot; goto_xy( 0, 0 ); }
      }
      break;
    case 's': if( !priv ) save_cursor(); break;                             /* SCOSC */
    case 'u': if( !priv ) restore_cursor(); break;                          /* SCORC */
    case 'x': if( P0(0) <= 1 ) reply2( "\033[%d;1;1;120;120;1;%dx", P0(0) + 2, 0 ); break;
    default: break;
  }
}

static void esc_dispatch( uint8_t f ){
  uint8_t i0 = ninter ? inter[0] : 0;

  if( i0 == '(' || i0 == ')' ){                 /* SCS: designate G0 / G1 */
    T.c.g[i0 == ')'] = (f == '0' || f == '2' || f == 'A') ? f : 'B';
    return;
  }
  if( i0 == '#' ){
    if( f == '8' ){                             /* DECALN */
      T.top = 0; T.bot = TERM_ROWS-1; T.c.origin = false;
      screen_fill_rows( 0, TERM_ROWS-1, CELL('E', COLOR_DEFAULT_FG, COLOR_DEFAULT_BG, 0) );
      goto_xy( 0, 0 );
    }
    return;                                     /* #3..#6 double size: ignored */
  }
  if( i0 ) return;

  switch( f ){                                  /* VT100 and VT52 */
    case 'c': term_reset(); return;
    case 'F': term_hook_set_font( term_hook_graphic_font() );
              T.c.g[0] = T.c.g[1] = 'B'; T.c.gl = 0; return;
    case 'G': term_hook_set_font( FONT_ASCII );
              T.c.g[0] = T.c.g[1] = 'B'; T.c.gl = 0; return;
    case '=': T.app_keypad = true;  return;
    case '>': T.app_keypad = false; return;
    default: break;
  }

  if( T.vt52 ){
    switch( f ){
      case 'A': move_rows( -1 ); break;
      case 'B': move_rows( 1 ); break;
      case 'C': move_cols( 1 ); break;
      case 'D': move_cols( -1 ); break;
      case 'H': goto_xy( 0, 0 ); break;
      case 'I': reverse_line_feed(); break;
      case 'J': erase_display( 0 ); break;
      case 'K': erase_line( 0 ); break;
      case 'Z': term_hook_reply( "\033/Z" ); break;
      case '<': T.vt52 = false; break;
      default: break;
    }
    return;
  }

  switch( f ){
    case '7': save_cursor(); break;                                    /* DECSC */
    case '8': restore_cursor(); break;                                 /* DECRC */
    case 'D': line_feed(); T.c.wrap_pending = false; break;            /* IND   */
    case 'E': T.c.x = 0; line_feed(); T.c.wrap_pending = false; break; /* NEL   */
    case 'H': T.tabs[T.c.x] = true; break;                             /* HTS   */
    case 'M': reverse_line_feed(); T.c.wrap_pending = false; break;    /* RI    */
    case 'Z': term_hook_reply( "\033[?1;2c" ); break;                  /* DECID */
    default: break;
  }
}

static void execute( uint8_t c ){               /* C0 controls */
  switch( c ){
    case 0x07: term_hook_bell(); break;                                       /* BEL */
    case 0x08: T.c.wrap_pending = false; if( T.c.x > 0 ) T.c.x--; break;      /* BS  */
    case 0x09: tab_forward( 1 ); break;                                       /* HT  */
    case 0x0A: case 0x0B:                                                     /* LF VT */
      line_feed();
      if( T.newline ) T.c.x = 0;
      T.c.wrap_pending = false;
      break;
    case 0x0C: erase_display( 2 ); break;       /* FF: clears the screen (extension) */
    case 0x0D: T.c.x = 0; T.c.wrap_pending = false; break;                    /* CR  */
    case 0x0E: T.c.gl = 1; break;                                             /* SO  */
    case 0x0F: T.c.gl = 0; break;                                             /* SI  */
    default: break;
  }
}

static void new_sequence(void){
  nparams = 0; priv = 0; ninter = 0;
  memset( params, 0, sizeof(params) );
}

void term_putc( uint8_t c ){
  activity = true;

  if( pstate == S_GFX ){       /* graphics packet: raw binary bytes */
    if( !gfx_feed( c ) ) pstate = S_GROUND;
    return;
  }
  if( pstate == S_GFX_OP ){    /* byte after ESC _ */
    int r = gfx_begin( c );
    if( r == 2 ) pstate = S_GFX;
    else if( r == 1 ) pstate = S_GROUND;
    else {                     /* not a graphics op: ordinary APC string */
      pstate = S_STRING;
      if( c == 0x07 || c == 0x18 || c == 0x1A ) pstate = S_GROUND;
      else if( c == 0x1B ) pstate = S_STRING_ESC;
    }
    return;
  }

  switch( pstate ){            /* strings: swallowed until BEL or ST */
    case S_STRING:
      if( c == 0x07 || c == 0x18 || c == 0x1A ) pstate = S_GROUND;
      else if( c == 0x1B ) pstate = S_STRING_ESC;
      return;
    case S_STRING_ESC:
      pstate = (c == '\\') ? S_GROUND : (c == 0x1B ? S_STRING_ESC : S_STRING);
      return;
    default: break;
  }

  if( c == 0x18 || c == 0x1A ){ pstate = S_GROUND; goto done; }          /* CAN SUB */
  if( c == 0x1B ){ pstate = S_ESC; new_sequence(); goto done; }
  if( c < 0x20 ){ execute( c ); goto done; }
  if( c == 0x7F ) goto done;                                            /* DEL */

  switch( pstate ){
    case S_GROUND:
      print( c );
      break;

    case S_ESC:
      if( c <= 0x2F ){                                   /* intermediate */
        if( ninter < MAX_INTER ) inter[ninter++] = c;
        pstate = S_ESC_INTER;
      } else if( c == '[' ){
        new_sequence(); pstate = S_CSI_PARAM;
      } else if( c == '_' ){
        pstate = S_GFX_OP;                               /* APC or graphics  */
      } else if( c == ']' || (!T.vt52 && (c == 'P' || c == '_' || c == '^' || c == 'X')) ){
        pstate = S_STRING;                               /* OSC DCS APC PM SOS */
      } else if( c == 'Y' && T.vt52 ){
        pstate = S_VT52_ROW;
      } else {
        pstate = S_GROUND;
        if( c != '\\' ) esc_dispatch( c );               /* '\\' = stray ST */
      }
      break;

    case S_ESC_INTER:
      if( c <= 0x2F ){ if( ninter < MAX_INTER ) inter[ninter++] = c; }
      else { pstate = S_GROUND; esc_dispatch( c ); }
      break;

    case S_CSI_PARAM:
      if( c >= '0' && c <= '9' ){
        if( nparams == 0 ) nparams = 1;
        int *p = &params[nparams-1];
        if( *p < 10000 ) *p = *p * 10 + (c - '0');
      } else if( c == ';' || c == ':' ){
        if( nparams == 0 ) nparams = 1;
        if( nparams < MAX_PARAMS ) params[nparams++] = 0;
      } else if( c >= '<' && c <= '?' ){
        if( nparams == 0 && !priv ) priv = c; else pstate = S_CSI_IGNORE;
      } else if( c <= 0x2F ){
        if( ninter < MAX_INTER ) inter[ninter++] = c;
        pstate = S_CSI_INTER;
      } else if( c >= 0x40 && c <= 0x7E ){
        pstate = S_GROUND; csi_dispatch( c );
      } else
        pstate = S_CSI_IGNORE;
      break;

    case S_CSI_INTER:
      if( c <= 0x2F ){ if( ninter < MAX_INTER ) inter[ninter++] = c; }
      else if( c >= 0x40 && c <= 0x7E ){ pstate = S_GROUND; csi_dispatch( c ); }
      else pstate = S_CSI_IGNORE;
      break;

    case S_CSI_IGNORE:
      if( c >= 0x40 && c <= 0x7E ) pstate = S_GROUND;
      break;

    case S_VT52_ROW:
      vt52_row = c - 0x20;
      pstate = S_VT52_COL;
      break;

    case S_VT52_COL:
      goto_xy( c - 0x20, vt52_row );
      pstate = S_GROUND;
      break;

    default:
      pstate = S_GROUND;
      break;
  }
done:
  publish();
}

void term_puts( const char *s ){ while( *s ) term_putc( (uint8_t)*s++ ); }

/* ------------------------------------------------------------------------
   Blinking
   ------------------------------------------------------------------------ */
void term_tick( uint32_t now ){
  static uint32_t t_cursor, t_text;
  static bool phase = true;
  if( activity ){                       /* steady cursor while data flows */
    activity = false;
    phase = true;
    t_cursor = now;
  } else if( now - t_cursor >= 525 ){
    t_cursor = now;
    phase = !phase;
  }
  if( now - t_text >= 700 ){
    t_text = now;
    video_state.blink_on = !video_state.blink_on;
  }
  video_state.cursor_on = T.cursor_visible && (!T.cursor_blink || phase);
}

/* ------------------------------------------------------------------------
   Local user interface
   ------------------------------------------------------------------------ */
void term_ui_enter(void){
  ui_saved = T;
  screen_snapshot_save();
  sgr_reset();                          /* menus are drawn in a clean state */
  T.c.g[0] = T.c.g[1] = 'B'; T.c.gl = 0;
  T.top = 0; T.bot = TERM_ROWS-1; T.c.origin = false;
  T.autowrap = true; T.insert = T.newline = T.vt52 = T.reverse = false;
  T.cursor_visible = true;
  pstate = S_GROUND;
  video_state.gfx_off = true;           /* menus are text only */
  publish();
}

void term_ui_leave(void){
  T = ui_saved;
  screen_snapshot_restore();
  video_state.gfx_off = false;
  pstate = S_GROUND;
  if( ui_reset_pending ){ ui_reset_pending = false; term_reset(); }
  publish();
}

void term_request_reset(void){ ui_reset_pending = true; }

void term_clear(void){
  screen_fill_rows( 0, TERM_ROWS-1, blank() );
  T.c.x = T.c.y = 0; T.c.wrap_pending = false;
  publish();
}

void term_show_cursor( bool v ){ T.cursor_visible = v; }
bool term_cursor_visible(void){ return T.cursor_visible; }
void term_get_cursor( int *x, int *y ){ *x = T.c.x; *y = T.c.y; }

void term_put_glyph( int x, int y, uint8_t glyph ){
  if( x >= 0 && x < TERM_COLS && y >= 0 && y < TERM_ROWS )
    screen_row( y )[x] = CELL( glyph, effective_fg(), T.c.bg, 0 );
}

const cell_t *term_debug_row( int y ){ return screen_row( y ); }

/* ------------------------------------------------------------------------
   Keyboard
   ------------------------------------------------------------------------ */
bool term_newline_mode(void){ return T.newline; }

const char *term_key_sequence( enum term_key k ){
  static char buf[4] = { 0x1B, 0, 0, 0 };
  static const char kp_vt100[] = "pqrstuvwxynMmkjo";   /* TK_KP0 .. TK_KP_SLASH */
  static const char *const vt100_keys[] = {
    [TK_HOME] = "\033[1~", [TK_INSERT] = "\033[2~", [TK_DELETE] = "\033[3~",
    [TK_END]  = "\033[4~", [TK_PGUP]   = "\033[5~", [TK_PGDN]   = "\033[6~",
    [TK_F1] = "\033OP", [TK_F2] = "\033OQ", [TK_F3] = "\033OR", [TK_F4] = "\033OS",
    [TK_F5] = "\033[15~", [TK_F6] = "\033[17~", [TK_F7] = "\033[18~", [TK_F8] = "\033[19~",
    [TK_F9] = "\033[20~", [TK_F10] = "\033[21~", [TK_F11] = "\033[23~", [TK_F12] = "\033[24~",
  };

  if( k <= TK_LEFT ){                                    /* arrows */
    if( T.vt52 ){ buf[1] = (char)("ABCD"[k]); buf[2] = 0; }
    else { buf[1] = T.app_cursor ? 'O' : '['; buf[2] = (char)("ABCD"[k]); }
    return buf;
  }
  if( k >= TK_KP0 ){                                     /* keypad */
    if( !T.app_keypad ) return NULL;
    if( T.vt52 ){
      if( k > TK_KP_ENTER ) return NULL;
      buf[1] = '?';
    } else
      buf[1] = 'O';
    buf[2] = kp_vt100[k - TK_KP0];
    return buf;
  }
  if( T.vt52 ){                                          /* VT52: PF1..PF4 only */
    if( k >= TK_F1 && k <= TK_F4 ){ buf[1] = (char)('P' + (k - TK_F1)); buf[2] = 0; return buf; }
    return NULL;
  }
  return vt100_keys[k];
}
