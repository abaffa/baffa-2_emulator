/* z180_glue.c - binds z180emu (Michal Tomek / MAME Z180 core) to baffa2emu.
 * GPL-2.0-or-later, like the code it links against. */
#include <stdio.h>
#include <string.h>
#include "z180.h"
#include "../../src/core/z180_glue.h"

int VERBOSE = 0;                      /* z180emu LOG() switch (to stderr) */

struct z180_state;                    /* opaque: defined inside z180.c */
UINT8 z180_readcontrol(struct z180_state *cpustate, offs_t port);
void  z180_writecontrol(struct z180_state *cpustate, offs_t port, UINT8 data);

static struct z180_device* g_cpu;
static z180g_callbacks g_cb;
static int g_trace;
static uint64_t g_instr;
static int g_asciAcc;

/* ---- bus adapters --------------------------------------------------------- */
static UINT8 mem_rd(offs_t a)          { return g_cb.mem_read(g_cb.user, a & 0xFFFFF); }
static void  mem_wr(offs_t a, UINT8 v) { g_cb.mem_write(g_cb.user, a & 0xFFFFF, v); }
static UINT8 io_rd(offs_t p)           { return g_cb.io_read(g_cb.user, (uint16_t)p); }
static void  io_wr(offs_t p, UINT8 v)  { g_cb.io_write(g_cb.user, (uint16_t)p, v); }

static struct address_space g_ram = { mem_rd, mem_wr, mem_rd };
static struct address_space g_io  = { io_rd,  io_wr,  NULL   };

static int irq0_ack(device_t* d, int n) { (void)d; (void)n; return 0xFF; }  /* RST 38h on the bus */

static int asci_rx(device_t* d, int ch) {
    (void)d;
    /* don't start a new character while RDR is still full: avoids overruns on paste */
    struct z180asci_channel* c = ch ? g_cpu->z180asci->m_chan1 : g_cpu->z180asci->m_chan0;
    if (c->m_stat & 0x80) return -1;
    return g_cb.asci_rx ? g_cb.asci_rx(g_cb.user, ch) : -1;
}
static void asci_tx(device_t* d, int ch, UINT8 v) { (void)d; if (g_cb.asci_tx) g_cb.asci_tx(g_cb.user, ch, v); }
static int  csio(int tx) { return g_cb.csio_xfer ? g_cb.csio_xfer(g_cb.user, tx) : 0xFF; }

/* called by the core before every instruction */
void debugger_instruction_hook(device_t* device, offs_t curpc) {
    (void)device;
    ++g_instr;
    if (g_trace && g_cb.trace) g_cb.trace(g_cb.user, (uint16_t)curpc);
}

/* ---- API ------------------------------------------------------------------ */
void z180g_create(const z180g_callbacks* cb, uint32_t xtal_hz) {
    g_cb = *cb;
    z180_csio_hook = csio;
    g_cpu = cpu_create_z180("Z180", Z180_TYPE_Z180, xtal_hz, &g_ram, NULL, &g_io, irq0_ack, NULL,
                            asci_rx, asci_tx, NULL, NULL, NULL, NULL);
    cpu_reset_z180(g_cpu);
}

void z180g_reset(void) {
    cpu_reset_z180(g_cpu);
    z180asci_device_reset(g_cpu->z180asci);   /* the core does not reset the ASCI on /RESET */
    g_asciAcc = 0;
}

int z180g_execute(int cycles) {
    int done = 0;
    while (done < cycles) {
        /* small slices so the ASCI bit clock stays close to the instruction stream */
        const int slice = (cycles - done) < 64 ? (cycles - done) : 64;
        cpu_execute_z180(g_cpu, slice);
        const int ran = slice - cpu_get_icount_z180(g_cpu);
        done += ran;
        /* ASCI: the channel timer counts BRG units of one PHI clock, x16 clock mode */
        g_asciAcc += ran;
        while (g_asciAcc >= 16) {
            g_asciAcc -= 16;
            z180asci_channel_device_timer(g_cpu->z180asci->m_chan0);
            z180asci_channel_device_timer(g_cpu->z180asci->m_chan1);
        }
    }
    return done;
}

uint32_t z180g_reg(int w) {
    static const int map[] = { Z180_PC, Z180_SP, Z180_AF, Z180_BC, Z180_DE, Z180_HL, Z180_IX, Z180_IY,
                               Z180_I, Z180_R, Z180_IM, Z180_IFF1, Z180_HALT };
    return cpu_get_state_z180(g_cpu, map[w]) & 0xFFFF;
}

static struct z180_state* st(void) { return (struct z180_state*)g_cpu->m_token; }

uint8_t z180g_in(uint16_t port) {
    const uint8_t icr = (uint8_t)cpu_get_state_z180(g_cpu, Z180_IOCR);
    if (((port ^ icr) & 0xFFC0) == 0) return z180_readcontrol(st(), port);
    return g_cb.io_read(g_cb.user, port);
}

void z180g_out(uint16_t port, uint8_t v) {
    const uint8_t icr = (uint8_t)cpu_get_state_z180(g_cpu, Z180_IOCR);
    if (((port ^ icr) & 0xFFC0) == 0) z180_writecontrol(st(), port, v);
    else g_cb.io_write(g_cb.user, port, v);
}

uint32_t z180g_translate(uint16_t la) {
    offs_t a = la;
    cpu_translate_z180(g_cpu, AS_PROGRAM, 0, &a);
    return a & 0xFFFFF;
}

void z180g_set_nmi(int on)          { z180_set_irq_line(g_cpu, INPUT_LINE_NMI, on ? ASSERT_LINE : CLEAR_LINE); }
void z180g_set_int(int line, int on){ z180_set_irq_line(g_cpu, line, on ? ASSERT_LINE : CLEAR_LINE); }
void z180g_trace_enable(int on)     { g_trace = on; }
uint64_t z180g_instructions(void)   { return g_instr; }

uint8_t z180g_internal(uint8_t off) {   /* side-effect-free registers only (CCR, CMR, ICR...) */
    const uint8_t icr = (uint8_t)cpu_get_state_z180(g_cpu, Z180_IOCR);
    return z180_readcontrol(st(), (offs_t)((icr & 0xC0) + (off & 0x3F)));
}
