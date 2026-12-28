// Where samples go. main.cpp sends each one to USB, Bluetooth and the card.
#pragma once
#include <OpenEngineTelemetry.h>

/** The most channels one stream can have here. */
const size_t kMostChannels = 8;

/** What this logger is and measures. It is defined in readings.cpp. */
extern OetDevice logger;

/** Set up the sensors' pins. */
void beginReadings();
/** Read whatever is due, and record() it. */
void takeReadings(uint32_t now);

void recordArray(uint8_t stream, uint32_t ms, const double *values, size_t count);

/** One sample: the stream, the time it was taken, then a reading for each of its channels, in order. NAN is no reading. */
template <typename... Readings>
void record(uint8_t stream, uint32_t ms, Readings... readings) {
  static_assert(sizeof...(readings) <= kMostChannels, "Raise kMostChannels in record.h.");
  const double values[] = {static_cast<double>(readings)...};
  recordArray(stream, ms, values, sizeof...(readings));
}
