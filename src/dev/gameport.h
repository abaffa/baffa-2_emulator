// gameport.h - BaffaVision Gameport (Augusto Baffa, Mar/2022): ColecoVision-style controller card.
//
// Decoding (IC2 74LS138: A=/WR, B=A5, C=A6, G1=A7, G2A=/M1 (via IC3A), G2B=/IORQ):
//   OUT 80h-9Fh  (Y0, CTRL_EN_2) -> SELECT = 0 : keypad mode     (SR latch IC3C/IC3D)
//   OUT C0h-DFh  (Y4, CTRL_EN_1) -> SELECT = 1 : joystick mode
//   IN  E0h-FFh  (Y7, CTRL_R)    -> A1 = 0: player 1 (IC4), A1 = 1: player 2 (IC5)
//
// Data byte (all inputs active low, 10K pull-ups):
//   D0..D3  joystick mode: UP, RIGHT, DOWN, LEFT of the selected player (IC4/IC5 -> IC6 B)
//           keypad mode:   KPU, KPR, KPD, KPL from the on-board keypad S1..S12 (IC6 A)
//   D4 ALT  (DB9 pin 9)   D5 QUADA (tied high)   D6 FIRE (DB9 pin 6)   D7 QUADB (tied low)
//   (JP2 BTN/CTRL = VCC would force joystick mode; JP5/JP6 select SEGA/COLECO pinout.)
//
// SELECT also goes to the controller (DB9), so the triggers are multiplexed by the pad itself,
// as on the ColecoVision and on a Sega Genesis pad:
//   OUT C0h (SELECT=1): D6 = primary trigger   (Coleco left button,  Genesis B), D4 = Genesis C
//   OUT 80h (SELECT=0): D6 = secondary trigger (Coleco right button, Genesis A), D4 = Genesis Start
// Ports are not fully decoded: 80h-9Fh, C0h-DFh (write, value ignored) and E0h-FFh (read;
// A1 = 0 player 1 e.g. FCh/EDh, A1 = 1 player 2 e.g. FFh/EEh), same as the ColecoVision.
//
// Keypad diode matrix (lines pulled low per key; same codes as a ColecoVision keypad):
//   1:R  2:L  3:U,R  4:U,D,L  5:D,L  6:U  7:R,L  8:R,D,L  9:D  0:U,D  S11:R,D  S12:U,L
#pragma once
#include <cstdint>

class GamePort {
public:
    // FIRE = primary trigger (Genesis B), FIRE2 = secondary trigger (Genesis A),
    // BTN_C / START = what DB9 pin 9 (ALT) carries in joystick / keypad mode.
    enum Btn { UP, RIGHT, DOWN, LEFT, FIRE, FIRE2, BTN_C, START, NBTN };

    void reset() { select_ = true; keys_ = 0; for (auto& p : pad_) p = 0; }

    // key: 1..12 = S1..S12 (S10 = '0', S11, S12)
    void setKey(int key, bool down) {
        if (key < 1 || key > 12) return;
        const uint16_t m = uint16_t(1u << key);
        keys_ = down ? uint16_t(keys_ | m) : uint16_t(keys_ & ~m);
    }
    void setButton(int player, Btn b, bool down) {
        uint16_t& p = pad_[player & 1];
        p = down ? uint16_t(p | (1u << b)) : uint16_t(p & ~(1u << b));
    }
    void releaseAll() { keys_ = 0; pad_[0] = pad_[1] = 0; }

    void write(uint8_t port) {
        if ((port & 0xE0) == 0x80) select_ = false;         // keypad mode
        else if ((port & 0xE0) == 0xC0) select_ = true;     // joystick mode
    }

    uint8_t read(uint8_t port) const {
        const uint16_t p = pad_[(port >> 1) & 1];           // A1 selects IC4 / IC5
        uint8_t low;                                         // 1 = pressed, before inversion
        if (select_) {
            low = uint8_t((p >> UP & 1) | (p >> RIGHT & 1) << 1 | (p >> DOWN & 1) << 2 | (p >> LEFT & 1) << 3);
        } else {
            low = keypadLines();
        }
        // the pad multiplexes pin 6 / pin 9 with SELECT
        const bool pin6 = select_ ? (p >> FIRE & 1) : (p >> FIRE2 & 1);
        const bool pin9 = select_ ? (p >> BTN_C & 1) : (p >> START & 1);
        uint8_t v = uint8_t(~low & 0x0F);
        if (!pin9) v |= 0x10;                               // D4 ALT  (pin 9)
        v |= 0x20;                                          // D5 QUADA tied high
        if (!pin6) v |= 0x40;                               // D6 FIRE (pin 6)
        return v;                                           // D7 QUADB tied low
    }

    bool joystickMode() const { return select_; }

private:
    uint8_t keypadLines() const {
        // bit0 KPU, bit1 KPR, bit2 KPD, bit3 KPL  (diodes D1..D22)
        static const uint8_t lines[13] = { 0,
            0x2,        // S1  1: R
            0x8,        // S2  2: L
            0x3,        // S3  3: U R
            0xD,        // S4  4: U D L
            0xC,        // S5  5: D L
            0x1,        // S6  6: U
            0xA,        // S7  7: R L
            0xE,        // S8  8: R D L
            0x4,        // S9  9: D
            0x5,        // S10 0: U D
            0x6,        // S11 *: R D
            0x9 };      // S12 #: U L
        uint8_t l = 0;
        for (int k = 1; k <= 12; ++k) if (keys_ & (1u << k)) l |= lines[k];
        return l;
    }

    bool select_ = true;
    uint16_t keys_ = 0;
    uint16_t pad_[2]{};
};
