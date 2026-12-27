// oetNextRun(): a number for OetDevice::begin() that differs every time the board starts, so that a restart isn't taken for a gap.
#pragma once
#include <Arduino.h>

#if defined(ESP32)
#include <esp_random.h>
/** 32 random bits. */
inline uint32_t oetNextRun() { return esp_random(); }
#elif defined(__AVR__)
#include <EEPROM.h>
/** A counter in EEPROM. It uses the 4 bytes from `address`, so choose another if your sketch keeps something there. */
inline uint32_t oetNextRun(int address = 0) {
  uint32_t run;
  EEPROM.get(address, run);
  EEPROM.put(address, ++run);
  return run;
}
#else
#error "OetRun.h knows ESP32 and AVR boards. On another, leave it out and give begin() a counter that survives power-off, or 32 random bits."
#endif
