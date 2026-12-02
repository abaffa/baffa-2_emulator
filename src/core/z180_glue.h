/* z180_glue.h - thin C API over the z180emu core (third_party/z180emu, GPL-2.0-or-later).
 * C++ code includes only this header; the MAME-style z180emu headers stay in C land.
 * The core is single-instance (global tables), so is this API. */
#ifndef Z180_GLUE_H
#define Z180_GLUE_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    void* user;
    uint8_t (*mem_read)(void* user, uint32_t phys);              /* 20-bit physical */
    void    (*mem_write)(void* user, uint32_t phys, uint8_t v);
    uint8_t (*io_read)(void* user, uint16_t port);               /* external I/O only */
    void    (*io_write)(void* user, uint16_t port, uint8_t v);
    int     (*asci_rx)(void* user, int ch);                      /* -1 = nothing waiting */
    void    (*asci_tx)(void* user, int ch, uint8_t v);
    int     (*csio_xfer)(void* user, int tx);                    /* raw TRDR (LSB first on wire) */
    void    (*trace)(void* user, uint16_t pc);                   /* optional, per instruction */
} z180g_callbacks;

enum { Z180G_PC, Z180G_SP, Z180G_AF, Z180G_BC, Z180G_DE, Z180G_HL, Z180G_IX, Z180G_IY,
       Z180G_I, Z180G_R, Z180G_IM, Z180G_IFF1, Z180G_HALT };

void     z180g_create(const z180g_callbacks* cb, uint32_t xtal_hz);
void     z180g_reset(void);
int      z180g_execute(int cycles);          /* returns PHI clocks actually executed */
uint32_t z180g_reg(int which);
uint8_t  z180g_in(uint16_t port);            /* honours ICR: internal or external */
void     z180g_out(uint16_t port, uint8_t v);
uint32_t z180g_translate(uint16_t logical);  /* MMU */
void     z180g_set_nmi(int asserted);
void     z180g_set_int(int line, int asserted);  /* line 0..2 = /INT0../INT2 */
void     z180g_trace_enable(int on);
uint64_t z180g_instructions(void);
uint8_t  z180g_internal(uint8_t offset);  /* read internal register by offset (00h-3Fh) */

#ifdef __cplusplus
}
#endif
#endif
