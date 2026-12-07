/* ==========================================================================
   palette.h - 256 colours palette (16 ANSI + 6x6x6 cube + 24 greys)
   ========================================================================== */
#ifndef PALETTE_H
#define PALETTE_H

#include <stdint.h>

/* colour profiles stored in the configuration: 0..6 monochrome tints,
   7 the ANSI colour mode. */
enum {
  PROFILE_WHITE, PROFILE_LIGHT_AMBER, PROFILE_DARK_AMBER, PROFILE_GREEN1,
  PROFILE_GREEN2, PROFILE_GREEN3, PROFILE_PURPLE, PROFILE_ANSI,
  PROFILE_COUNT
};

void        palette_build( uint8_t profile );
const char *palette_profile_name( uint8_t profile );
void        palette_rgb( uint8_t index, uint8_t rgb[3] );        /* 8 bits/channel */
uint8_t     palette_nearest( uint8_t r, uint8_t g, uint8_t b );  /* 16..255 */

#endif
