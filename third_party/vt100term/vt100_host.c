/* vt100_host.c - glue between the VT100 Term firmware code and a PC program */
#include <stdbool.h>
#include <stddef.h>
#include "vt100_host.h"
#include "src/term/term.h"
#include "src/video/render.h"
#include "src/video/glyphs.h"
#include "src/video/palette.h"
#include "src/video/fonts.h"
#include "src/gfx/gfx.h"

/* vt_key and term_key must match (a negative array size stops the build otherwise) */
typedef char vt_key_matches_term_key[ (int)VTK_KP_SLASH == (int)TK_KP_SLASH ? 1 : -1 ];

static vt_reply_fn reply_fn;
static vt_bell_fn  bell_fn;
static void       *cb_ctx;
static uint8_t     font_id = FONT_ASCII, graph_id = FONT_NUPETSCII_MONO8;
static uint32_t    argb_of[65536];          /* renderer pixel -> 0xAARRGGBB */
static bool        in_vblank;
//static uint8_t     acks[256];                /* frame answers not sent yet   */
//static uint8_t     ack_head, ack_tail;
static uint64_t ack_pending = 0;
static uint8_t ack_next = 0;

/* hooks called by the terminal code */
void term_hook_reply( const char *s ){
  int n = 0;
  while( s[n] ) n++;
  if( reply_fn ) reply_fn( (const uint8_t *)s, n, cb_ctx );
}

/*
void gfx_hook_reply( const uint8_t *d, int n ){
  if( in_vblank && n == 2 && d[0] == GFX_EV_FRAME ){ acks[ack_tail++] = d[1]; return; }
  if( reply_fn ) reply_fn( d, n, cb_ctx );
}
*/
void gfx_hook_reply(const uint8_t* d, int n)
{
    if (in_vblank && n == 2 && d[0] == GFX_EV_FRAME)
    {
        if (ack_pending == 0)
            ack_next = d[1];

        ++ack_pending;

        return;
    }

    if (reply_fn)
        reply_fn(d, n, cb_ctx);
}

void term_hook_bell( void ){ if( bell_fn ) bell_fn( cb_ctx ); }
uint8_t term_hook_font( void ){ return font_id; }
uint8_t term_hook_graphic_font( void ){ return graph_id; }
void term_hook_set_font( uint8_t id ){ font_id = id; fonts_select( font_id, graph_id ); }

void vt_init( vt_reply_fn reply, vt_bell_fn bell, void *ctx ){
  
    reply_fn = reply;
    bell_fn = bell;
    cb_ctx = ctx;

    ack_pending = 0;
    ack_next = 0;

    reply_fn = reply; bell_fn = bell; cb_ctx = ctx;
  for( uint32_t p=0; p<65536; p++ ){        /* host pixel: R 0-4, G 6-10, B 11-15 */
    uint32_t r = (p & 31) << 3, g = ((p >> 6) & 31) << 3, b = ((p >> 11) & 31) << 3;
    r |= r >> 5; g |= g >> 5; b |= b >> 5;
    argb_of[p] = 0xFF000000u | (r << 16) | (g << 8) | b;
  }
  glyphs_init();
  palette_build( PROFILE_ANSI );
  fonts_select( font_id, graph_id );
  video_state.blink_on = true;
  term_init();
}


void vt_putc( uint8_t c ){ term_putc( c ); }

void vt_tick( uint32_t now_ms ){ term_tick( now_ms ); }

/* the firmware draws one graphics frame per vertical blanking and answers
   06 n; here a frame is drawn at once and its answer waits for this call,
   one answer per call */

/*
void vt_vblank( void ){
  in_vblank = true;
  gfx_task();
  in_vblank = false;
  if( ack_head != ack_tail ){
    uint8_t r[2] = { GFX_EV_FRAME, acks[ack_head++] };
    if( reply_fn ) reply_fn( r, 2, cb_ctx );
  }
}
*/
void vt_vblank(void)
{
    in_vblank = true;

    gfx_task();

    in_vblank = false;

    if (ack_pending > 0)
    {
        uint8_t r[2] = {
            GFX_EV_FRAME,
            ack_next++
        };

        --ack_pending;

        if (reply_fn)
            reply_fn(r, 2, cb_ctx);
    }
}

void vt_render( uint32_t *argb ){
  static uint32_t line[VT_WIDTH / 2];
  for( int y=0; y<VT_HEIGHT; y++, argb += VT_WIDTH ){
    render_line( line, y );
    for( int i=0; i<VT_WIDTH / 2; i++ ){
      argb[2*i]     = argb_of[line[i] & 0xFFFF];
      argb[2*i + 1] = argb_of[line[i] >> 16];
    }
  }
}

const char *vt_key_sequence( enum vt_key key ){ return term_key_sequence( (enum term_key)key ); }
int vt_newline_mode( void ){ return term_newline_mode(); }
int vt_keyboard_raw( void ){ return gfx_keyboard_raw(); }
