/* vt100_host.h - VT100 Term (RP2040 VGA terminal firmware) running on a PC.
   The terminal code in src/ is the firmware's, unchanged; this is the glue:
   bytes in, keys out, a 640x480 picture. One terminal per process. */
#ifndef VT100_HOST_H
#define VT100_HOST_H
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { VT_WIDTH = 640, VT_HEIGHT = 480 };

/* special keys, same order as enum term_key (src/term/term.h) */
enum vt_key {
  VTK_UP, VTK_DOWN, VTK_RIGHT, VTK_LEFT,
  VTK_HOME, VTK_END, VTK_INSERT, VTK_DELETE, VTK_PGUP, VTK_PGDN,
  VTK_F1, VTK_F2, VTK_F3, VTK_F4, VTK_F5, VTK_F6, VTK_F7, VTK_F8, VTK_F9, VTK_F10, VTK_F11, VTK_F12,
  VTK_KP0, VTK_KP1, VTK_KP2, VTK_KP3, VTK_KP4, VTK_KP5, VTK_KP6, VTK_KP7, VTK_KP8, VTK_KP9,
  VTK_KP_DOT, VTK_KP_ENTER, VTK_KP_MINUS, VTK_KP_PLUS, VTK_KP_STAR, VTK_KP_SLASH
};

/* answers of the terminal to the host (DA, DSR, graphics replies) and BEL */
typedef void (*vt_reply_fn)( const uint8_t *data, int len, void *ctx );
typedef void (*vt_bell_fn)( void *ctx );

void        vt_init( vt_reply_fn reply, vt_bell_fn bell, void *ctx );
void        vt_putc( uint8_t c );             /* byte from the host                    */
void        vt_tick( uint32_t now_ms );       /* cursor and text blinking              */
void        vt_vblank( void );                /* 60 Hz: answers of the graphics frames */
void        vt_render( uint32_t *argb );      /* VT_WIDTH x VT_HEIGHT, 0xAARRGGBB      */
const char *vt_key_sequence( enum vt_key key ); /* special key -> sequence, or NULL    */
int         vt_newline_mode( void );          /* LNM: Return sends CR LF               */
int         vt_keyboard_raw( void );          /* game keyboard mode (ESC _ K 1)        */

#ifdef __cplusplus
}
#endif
#endif
