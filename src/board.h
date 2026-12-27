// Which pin does what. If you change the board, change this file, and the table in HARDWARE.md with it.
#pragma once
#include <sdkconfig.h>

#if defined(CONFIG_IDF_TARGET_ESP32S3)
const int kTachPin = 4;
const int kWidebandPin = 1;  // ADC1: GPIO 1 to 10
const int kBatteryPin = 2;
const int kCardSelectPin = 10, kCardClockPin = 12, kCardMisoPin = 13, kCardMosiPin = 11;
#else
const int kTachPin = 27;
const int kWidebandPin = 34;  // ADC1: GPIO 32 to 39
const int kBatteryPin = 35;
const int kCardSelectPin = 5, kCardClockPin = 18, kCardMisoPin = 19, kCardMosiPin = 23;
#endif
// The BOOT button on most dev boards. Press it while driving to mark a moment in the log.
const int kMarkPin = 0;

// What the dividers divide by: (top + bottom) / bottom.
const float kWidebandDivider = (15 + 10) / 10.0;  // 15k over 10k: 5 V at the gauge is 2 V at the pin
const float kBatteryDivider = (100 + 15) / 15.0;  // 100k over 15k: 16 V is 2.1 V

// Tach pulses for each turn of the crankshaft. A four-stroke with one coil has half its number of cylinders: 4 for a V8.
const float kPulsesPerTurn = 4;
