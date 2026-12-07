/* ==========================================================================
   screen.c - character cell pages
   ========================================================================== */
#include <string.h>
#include "screen.h"
#include "../video/render.h"

static row_t   store[2][TERM_ROWS];          /* main + alternate page storage */
static row_t  *map[2][TERM_ROWS];            /* row pointers per page         */
static int     active;
static row_t   snap_rows[TERM_ROWS];         /* menu snapshot                 */
static row_t  *snap_map[TERM_ROWS];

static inline void fill( cell_t *p, int n, cell_t v ){ while( n-- > 0 ) *p++ = v; }
static inline int  clampi( int v, int lo, int hi ){ return v < lo ? lo : v > hi ? hi : v; }

void screen_init(void){
  for( int p=0; p<2; p++ )
    for( int y=0; y<TERM_ROWS; y++ ){
      map[p][y] = &store[p][y];
      fill( store[p][y].c, TERM_COLS, CELL(' ', COLOR_DEFAULT_FG, COLOR_DEFAULT_BG, 0) );
    }
  screen_select_page( 0 );
}

void screen_select_page( int page ){
  active = page ? 1 : 0;
  video_state.rows = (row_t * volatile *)map[active];
}

int screen_page(void){ return active; }

cell_t *screen_row( int y ){ return map[active][y]->c; }

void screen_fill( int y, int x0, int x1, cell_t v ){
  x0 = clampi( x0, 0, TERM_COLS-1 ); x1 = clampi( x1, 0, TERM_COLS-1 );
  if( x1 >= x0 ) fill( &map[active][y]->c[x0], x1 - x0 + 1, v );
}

void screen_fill_rows( int y0, int y1, cell_t v ){
  for( int y=y0; y<=y1; y++ ) fill( map[active][y]->c, TERM_COLS, v );
}

void screen_fill_page( int page, cell_t v ){
  for( int y=0; y<TERM_ROWS; y++ ) fill( map[page][y]->c, TERM_COLS, v );
}

void screen_scroll_up( int top, int bot, int n, cell_t blank ){
  row_t **m = map[active];
  if( top > bot || n <= 0 ) return;
  if( n > bot - top + 1 ) n = bot - top + 1;
  row_t *tmp[TERM_ROWS];
  memcpy( tmp, &m[top], n * sizeof(row_t *) );                 /* rows leaving */
  memmove( &m[top], &m[top + n], (bot - top + 1 - n) * sizeof(row_t *) );
  for( int i=0; i<n; i++ ){
    fill( tmp[i]->c, TERM_COLS, blank );
    m[bot - n + 1 + i] = tmp[i];
  }
}

void screen_scroll_down( int top, int bot, int n, cell_t blank ){
  row_t **m = map[active];
  if( top > bot || n <= 0 ) return;
  if( n > bot - top + 1 ) n = bot - top + 1;
  row_t *tmp[TERM_ROWS];
  memcpy( tmp, &m[bot - n + 1], n * sizeof(row_t *) );
  memmove( &m[top + n], &m[top], (bot - top + 1 - n) * sizeof(row_t *) );
  for( int i=0; i<n; i++ ){
    fill( tmp[i]->c, TERM_COLS, blank );
    m[top + i] = tmp[i];
  }
}

void screen_insert_cells( int y, int x, int n, cell_t blank ){
  cell_t *c = screen_row( y );
  n = clampi( n, 1, TERM_COLS - x );
  memmove( &c[x + n], &c[x], (TERM_COLS - x - n) * sizeof(cell_t) );
  fill( &c[x], n, blank );
}

void screen_delete_cells( int y, int x, int n, cell_t blank ){
  cell_t *c = screen_row( y );
  n = clampi( n, 1, TERM_COLS - x );
  memmove( &c[x], &c[x + n], (TERM_COLS - x - n) * sizeof(cell_t) );
  fill( &c[TERM_COLS - n], n, blank );
}

void screen_snapshot_save(void){
  for( int y=0; y<TERM_ROWS; y++ ){
    snap_map[y] = map[active][y];
    snap_rows[y] = *map[active][y];
  }
}

void screen_snapshot_restore(void){
  for( int y=0; y<TERM_ROWS; y++ ){
    map[active][y] = snap_map[y];
    *snap_map[y] = snap_rows[y];
  }
}
