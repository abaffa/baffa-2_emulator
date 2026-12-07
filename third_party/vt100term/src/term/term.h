/* ==========================================================================
   term.h - VT100 / VT52 / ANSI terminal emulation

   Platform independent: everything touching the hardware goes through the
   term_hook_xxx() functions, implemented by the firmware (src/main.c) and by
   the host test driver (test/termhost.c).
   ========================================================================== */
#ifndef TERM_H
#define TERM_H

#include <stdint.h>
#include <stdbool.h>
#include "cell.h"

/* --- data from the host ----------------------------------------------- */
void term_init(void);                  /* power-on state                     */
void term_reset(void);                 /* RIS (ESC c)                        */
void term_putc( uint8_t c );           /* one byte received from the host   */
void term_puts( const char *s );       /* local output (menus, CLI)          */
void term_tick( uint32_t now_ms );     /* cursor and text blinking           */

/* --- local user interface (menus) ----------------------------------- */
void term_ui_enter(void);              /* save screen + state, clean state   */
void term_ui_leave(void);              /* restore screen + state             */
void term_request_reset(void);         /* RIS when the UI is left            */
void term_clear(void);                 /* clear the page, cursor home        */
void term_show_cursor( bool visible );
bool term_cursor_visible(void);
void term_get_cursor( int *x, int *y );
void term_put_glyph( int x, int y, uint8_t glyph );   /* raw glyph index      */

/* --- keyboard --------------------------------------------------------- */
enum term_key {
  TK_UP, TK_DOWN, TK_RIGHT, TK_LEFT,
  TK_HOME, TK_END, TK_INSERT, TK_DELETE, TK_PGUP, TK_PGDN,
  TK_F1, TK_F2, TK_F3, TK_F4, TK_F5, TK_F6, TK_F7, TK_F8, TK_F9, TK_F10, TK_F11, TK_F12,
  TK_KP0, TK_KP1, TK_KP2, TK_KP3, TK_KP4, TK_KP5, TK_KP6, TK_KP7, TK_KP8, TK_KP9,
  TK_KP_DOT, TK_KP_ENTER, TK_KP_MINUS, TK_KP_PLUS, TK_KP_STAR, TK_KP_SLASH,
  TK_COUNT
};
/* bytes to send for a special key, NULL = send the normal character.
   Depends on DECCKM, DECKPAM and VT52 mode. */
const char *term_key_sequence( enum term_key key );
bool term_newline_mode(void);          /* LNM: RETURN sends CR LF            */

/* --- host test-suite ---------------------------------------------------- */
const cell_t *term_debug_row( int y );

/* --- hooks implemented by the platform ----------------------------------- */
void    term_hook_reply( const char *s );     /* answer to the host (DA, DSR..) */
void    term_hook_bell(void);
uint8_t term_hook_font(void);                 /* active font id                 */
uint8_t term_hook_graphic_font(void);         /* font used by ESC F             */
void    term_hook_set_font( uint8_t font_id );

#endif
