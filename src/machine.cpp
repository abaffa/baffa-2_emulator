#include "machine.h"

Machine::Machine(const BoardConfig& c)
    : cfg(c), ram(512 * 1024, 0x00), psg(c.psgClockDiv2 ? 3579545.0 / 2.0 : 3579545.0) {
    rom.writeEnabled = cfg.romWriteEnable;
    for (auto& s : sn) s.setClock(cfg.snClockHz);
}

void Machine::reset() {
    psg.reset();
    tms.reset();
    for (auto& s : sn) s.reset();      // the real chip has no reset pin; silence them anyway
    gameport.reset();
    frameClock_ = 0;
}

bool Machine::expansionRead(uint8_t p, uint8_t& v) {
    if (cfg.gameportEnabled && (p & 0xE0) == 0xE0) { v = gameport.read(p); return true; }   // CTRL_R
    if (tmsSelected(p)) {
        if (!(p & 1)) v = tms.readData();
        else { v = tms.readStatus(); tmsIrqChanged(tms.irq()); }   // status read clears /INT
        return true;
    }
    return false;
}

void Machine::expansionWrite(uint8_t p, uint8_t v) {
    if (cfg.gameportEnabled) gameport.write(p);               // 80h-9Fh / C0h-DFh: mode latch only
    if (cfg.snEnabled)
        for (int i = 0; i < 2; ++i)
            if ((p & cfg.snMask) == (cfg.snPort[i] & cfg.snMask)) sn[i].write(v);
    if (tmsSelected(p)) {
        if (p & 1) { tms.writeControl(v); tmsIrqChanged(tms.irq()); }   // R1.IE may change
        else tms.writeData(v);
    }
}
