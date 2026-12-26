/* ==========================================================================
   gfx.h - graphics extension: per-row display modes, bitmap, tiles, sprites

   The screen is still 30 rows of 16 scanlines. Each row has a display mode
   (the "line table", like the I register trick of the ZX81 hi-res modes):

     GFX_ROW_TEXT    the terminal text, normal font                 (default)
     GFX_ROW_BITMAP  640 pixels of the bitmap, colours from attributes
     GFX_ROW_TILES0  the terminal text drawn with tile bank 0
     GFX_ROW_TILES1  the terminal text drawn with tile bank 1

   The bitmap is 640x480, 1 bit per pixel, with one colour attribute (fg/bg)
   per 8x8 pixel block, like the ZX Spectrum. It scrolls vertically (wraps
   around) by gfx_scroll lines and, from version 5, horizontally by
   gfx_hscroll pixels (2 pixel steps); the attributes scroll with it.

   A bitmap row needs no special renderer: each attribute cell holds the glyph
   index = its column and the "glyph row" pointer of the scanline is the
   bitmap line, so the assembly loop reads bitmap[line][column].

   Commands arrive as binary packets "ESC _ <op> <args>" (docs/VT_COMMANDS.md).
   Drawing commands between "ESC _ [" and "ESC _ ]" form a frame: they are
   kept in a buffer and executed by core 1 in the vertical blanking interval,
   all at once, so sprites never flicker or tear.
   ========================================================================== */
#ifndef VT_GFX_H
#define VT_GFX_H

#include <stdint.h>
#include <stdbool.h>
#include "../term/cell.h"

#define GFX_W          SCREEN_W               /* 640                         */
#define GFX_H          SCREEN_H               /* 480                         */
#define GFX_BPL        (GFX_W / 8)            /* 80 bytes per bitmap line     */
#define GFX_ATTR_H     8                      /* attribute block: 8x8 pixels  */
#define GFX_ATTR_ROWS  (GFX_H / GFX_ATTR_H)   /* 60                          */
#define GFX_TILE_BANKS 2
#define GFX_PATTERNS   256
#define GFX_POOL_SIZE  32768                  /* pattern (sprite) memory      */
#define GFX_BATCH_SIZE 8192                   /* bytes of commands per frame  */
#define GFX_REC_SIZE   16384                  /* recorded drawing (ESC _ U)   */
#define GFX_PAT_MAX_W  8                      /* bytes (64 pixels)            */
#define GFX_CIMAGES    128                    /* colour images (ESC _ I)      */
#define GFX_CPOOL_SIZE 16384                  /* their memory (4 bit pixels)  */
#define GFX_CPALETTES  4                      /* 16 colours each (ESC _ Y)    */
#define GFX_CSPRITES   32                     /* colour sprites (ESC _ H)     */
#define GFX_PAT_MAX_H  128

enum { GFX_ROW_TEXT, GFX_ROW_BITMAP, GFX_ROW_TILES0, GFX_ROW_TILES1, GFX_ROW_MODES };

/* bytes sent to the host */
#define GFX_EV_PRESS   0x01                   /* + HID usage (game keyboard)  */
#define GFX_EV_RELEASE 0x02                   /* + HID usage                  */
#define GFX_EV_QUERY   0x05                   /* + 'G' + version              */
#define GFX_EV_FRAME   0x06                   /* + frame number (0..255)      */
#define GFX_VERSION    6

/* read by the renderer (core 1) */
extern uint8_t  gfx_bitmap[GFX_H][GFX_BPL];
extern cell_t   gfx_attr[GFX_ATTR_ROWS][TERM_COLS];
extern uint8_t  gfx_tiles[GFX_TILE_BANKS][GLYPH_H][256];
extern volatile uint8_t  gfx_row_mode[TERM_ROWS];
extern volatile uint16_t gfx_scroll;
extern volatile uint16_t gfx_hscroll;   /* screen x 0 shows bitmap x hscroll  */
extern volatile uint8_t  gfx_hflags;
#define GFX_H_WRAP  1                   /* patterns, sprite planes wrap in x  */
#define GFX_H_MASK  2                   /* the first 8 pixels of bitmap rows black */
#define GFX_H_MASKR 4                   /* the last 8 pixels too               */
#define GFX_H_LINES 8                   /* + gfx_hline[screen line] (ESC _ h)  */
extern uint16_t gfx_hline[GFX_H];       /* 0 - 638, even: added to gfx_hscroll */
/* column bands (ESC _ k, version 6): up to GFX_CBANDS runs of whole
   cells (8 pixel columns) that show the bitmap scrolled down by their own
   v lines (on top of gfx_scroll). While any band is set, bitmap lines are
   not scrolled sideways (the bands show their own columns). Kept sorted
   by first column; the renderer skips a band that overlaps the one before */
#define GFX_CBANDS 4
typedef struct { uint8_t c0, n; uint16_t v; } gfx_cband_t;
extern gfx_cband_t gfx_cband[GFX_CBANDS];
extern volatile uint8_t gfx_ncband;

/* hooks implemented by the platform (src/main.c, test/termhost.c) */
void gfx_hook_reply( const uint8_t *data, int len );

void gfx_init(void);
void gfx_reset(void);                   /* ESC _ R and RIS                    */

/* parser: ESC _ was received and c is the next byte. Returns 0 when c is
   not a graphics op (the caller treats the sequence as a normal APC string),
   1 when the packet is complete, 2 when more bytes follow (gfx_feed). */
int  gfx_begin( uint8_t c );
/* next byte of the packet; returns false when the packet is complete */
bool gfx_feed( uint8_t c );

bool gfx_keyboard_raw(void);            /* game keyboard mode is on           */
void gfx_task(void);                    /* core 0 main loop: frame replies    */
void gfx_vblank(void);                  /* core 1, after the last visible line*/
/* core 1: the colour sprites over scanline y (out: 640 pixels of 16 bits) */
void gfx_csprite_line( uint32_t *out, int y );

#endif
