/* ==========================================================================
   screen.h - character cell pages (main + alternate) and their primitives

   Rows are reached through a table of row pointers per page, so scrolling a
   region is a rotation of pointers. The visible page is published to the
   renderer through video_state.rows.
   ========================================================================== */
#ifndef TERM_SCREEN_H
#define TERM_SCREEN_H

#include <stdbool.h>
#include "cell.h"

void    screen_init(void);
void    screen_select_page( int page );          /* 0 = main, 1 = alternate */
int     screen_page(void);
cell_t *screen_row( int y );                     /* active page             */

void screen_fill( int y, int x0, int x1, cell_t v );         /* inclusive */
void screen_fill_rows( int y0, int y1, cell_t v );           /* inclusive */
void screen_fill_page( int page, cell_t v );
void screen_scroll_up( int top, int bot, int n, cell_t blank );
void screen_scroll_down( int top, int bot, int n, cell_t blank );
void screen_insert_cells( int y, int x, int n, cell_t blank );
void screen_delete_cells( int y, int x, int n, cell_t blank );

/* snapshot of the active page (used while a local menu is displayed) */
void screen_snapshot_save(void);
void screen_snapshot_restore(void);

#endif
