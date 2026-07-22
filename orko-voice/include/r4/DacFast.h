#pragma once

#include <Arduino.h>

// Low-latency 12-bit DAC access for UNO R4 (Renesas RA4M1).
// Based on register patterns from the Arduino UNO R4 community examples.

namespace r4 {

#define ORKO_MSTP_MSTPCRD ((volatile uint32_t *)(0x40047008))
#define ORKO_MSTPD20 20

#define ORKO_DAC12_DADR0 ((volatile uint16_t *)(0x40058E00))
#define ORKO_DAC12_DACR ((volatile uint8_t *)(0x40058E04))
#define ORKO_DAC12_DADPR ((volatile uint8_t *)(0x40058E05))
#define ORKO_DAC12_DAADSCR ((volatile uint8_t *)(0x40058E06))
#define ORKO_DAC12_DAVREFCR ((volatile uint8_t *)(0x40058E07))
#define ORKO_PFS_P014PFS ((volatile uint32_t *)(0x40040838))

inline void dacBegin() {
  *ORKO_MSTP_MSTPCRD &= ~(0x01u << ORKO_MSTPD20);

  *ORKO_DAC12_DADPR = 0x00;
  *ORKO_DAC12_DAADSCR = 0x00;
  *ORKO_DAC12_DAVREFCR = 0x00;
  *ORKO_DAC12_DADR0 = 0x0000;
  delayMicroseconds(10);
  *ORKO_DAC12_DAVREFCR = 0x01;
  *ORKO_DAC12_DACR = 0x5F;
  delayMicroseconds(5);
  *ORKO_DAC12_DADR0 = 0x0800;

  *ORKO_PFS_P014PFS = 0x00000000;
  *ORKO_PFS_P014PFS |= (0x1u << 15);
}

inline void dacWrite(uint16_t value12) {
  if (value12 > 4095) {
    value12 = 4095;
  }
  *ORKO_DAC12_DADR0 = value12;
}

}  // namespace r4
