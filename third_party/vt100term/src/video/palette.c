/* ==========================================================================
   palette.c - colour palette in the scanvideo pixel format
   ========================================================================== */
#include "palette.h"
#include "video_tables.h"

#ifdef VT_TARGET
#include "pico/scanvideo.h"
#define RGB555(r,g,b) PICO_SCANVIDEO_PIXEL_FROM_RGB5(r,g,b)
#else
#define RGB555(r,g,b) ((uint16_t)(((r)&31u) | (((g)&31u)<<6) | (((b)&31u)<<11)))
#endif

uint16_t pal16[256];
uint32_t pal32[256];

static const uint8_t ansi16[16][3] = {
  {0x00,0x00,0x00},{0xAA,0x00,0x00},{0x00,0xAA,0x00},{0xAA,0x55,0x00},
  {0x00,0x00,0xAA},{0xAA,0x00,0xAA},{0x00,0xAA,0xAA},{0xAA,0xAA,0xAA},
  {0x55,0x55,0x55},{0xFF,0x55,0x55},{0x55,0xFF,0x55},{0xFF,0xFF,0x55},
  {0x55,0x55,0xFF},{0xFF,0x55,0xFF},{0x55,0xFF,0xFF},{0xFF,0xFF,0xFF} };

/* tint of the monochrome profiles, channel weights in 1/256 */
static const struct { const char *name; uint16_t r, g, b; } profiles[PROFILE_COUNT] = {
  { "White",       256, 256, 256 },
  { "Light Amber", 256, 205,   0 },
  { "Dark Amber",  256, 192,   0 },
  { "Green1",       51, 256,   0 },
  { "Green2",        0, 256,  51 },
  { "Green3",        0, 256, 102 },
  { "Purple",      230, 102, 205 },
  { "ANSI Colour", 256, 256, 256 },
};

const char *palette_profile_name( uint8_t p ){
  return p < PROFILE_COUNT ? profiles[p].name : "?";
}

void palette_rgb( uint8_t i, uint8_t rgb[3] ){
  static const uint8_t level[6] = { 0, 95, 135, 175, 215, 255 };
  if( i < 16 ){
    rgb[0] = ansi16[i][0]; rgb[1] = ansi16[i][1]; rgb[2] = ansi16[i][2];
  } else if( i < 232 ){
    i -= 16;
    rgb[0] = level[i / 36]; rgb[1] = level[(i / 6) % 6]; rgb[2] = level[i % 6];
  } else
    rgb[0] = rgb[1] = rgb[2] = (uint8_t)(8 + 10 * (i - 232));
}

uint8_t palette_nearest( uint8_t r, uint8_t g, uint8_t b ){
  int best = 16, bestd = 0x7FFFFFFF;
  for( int i=16; i<256; i++ ){
    uint8_t c[3];
    palette_rgb( (uint8_t)i, c );
    int dr = r - c[0], dg = g - c[1], db = b - c[2];
    int d = 2*dr*dr + 4*dg*dg + 3*db*db;
    if( d < bestd ){ bestd = d; best = i; }
  }
  return (uint8_t)best;
}

static uint8_t scale( uint32_t v, uint16_t w ){
  v = (v * w) >> 8;
  return (uint8_t)(v > 255 ? 255 : v);
}

void palette_build( uint8_t profile ){
  if( profile >= PROFILE_COUNT ) profile = PROFILE_ANSI;
  for( int i=0; i<256; i++ ){
    uint8_t c[3];
    palette_rgb( (uint8_t)i, c );
    if( profile != PROFILE_ANSI ){
      /* monochrome: luminance -> intensity of the tint. Default text
         (light grey) ~85%, white 100%, any colour at least 25% */
      uint32_t lum = (299u*c[0] + 587u*c[1] + 114u*c[2]) / 1000u;
      uint32_t v = 0;
      if( lum ){ v = 64 + (lum * 5 / 4) * 192 / 255; if( v > 255 ) v = 255; }
      c[0] = scale( v, profiles[profile].r );
      c[1] = scale( v, profiles[profile].g );
      c[2] = scale( v, profiles[profile].b );
    }
    pal16[i] = RGB555( c[0] >> 3, c[1] >> 3, c[2] >> 3 );
    pal32[i] = pal16[i] * 0x10001u;
  }
}
