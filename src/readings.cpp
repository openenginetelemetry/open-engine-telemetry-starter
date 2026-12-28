// What this logger measures. To add a sensor: a channel in the list, a function that reads it, and its reading in takeReadings()
// in the same place in the order. AGENTS.md has the rules.
#include <OpenEngineTelemetry.h>

#include "board.h"
#include "record.h"

// ---- What is measured

const OetChannel kEngine[] = {
    OetChannel("engine.rpm", "rpm").range(0, 6000).decimals(0).packed(OET_U16),
    OetChannel("input.voltage", "V", "Wideband output").range(0, 5).packed(OET_U16, 0.001),
};
const OetChannel kElectrical[] = {
    OetChannel("electrical.battery", "V").range(8, 16).decimals(2).packed(OET_U16, 0.001),
};
const OetStream kStreams[] = {
    OetStream(1, 50, kEngine).name("engine"),           // every 50 ms
    OetStream(2, 1000, kElectrical).name("electrical"),  // every second
};

// What the wideband's volts mean, from its manual. The raw volts are logged, so a wrong table can be put right afterwards.
const OetPoint kLambda[] = {{0.5, 0.578}, {4.5, 1.224}};
const OetCalculated kCalculated[] = {OetCalculated("mixture.lambda", "lambda", "input.voltage", kLambda).name("Wideband")};

OetDevice logger("Example", "Starter logger", kStreams);

// ---- Reading it

#if defined(SIMULATED)

void beginReadings() { logger.firmware("0.1.0").calculated(kCalculated).simulated(); }

void takeReadings(uint32_t now) {
  const float swing = sin(now / 3000.0);
  if (logger.due(1, now)) record(1, now, 1700 + 900 * swing, 3.1 - 0.4 * swing);
  if (logger.due(2, now)) record(2, now, 13.9 + 0.1 * swing);
}

#else

namespace {

const uint32_t kShortestPulseUs = 1000;  // anything quicker is noise: 15,000 rpm on a V8
const uint32_t kStoppedUs = 1000000;     // no pulse for this long is a stopped engine

portMUX_TYPE tachLock = portMUX_INITIALIZER_UNLOCKED;
volatile uint32_t pulses = 0, lastPulseUs = 0;

void IRAM_ATTR onTachPulse() {
  const uint32_t now = micros();
  portENTER_CRITICAL_ISR(&tachLock);
  if (!pulses || now - lastPulseUs >= kShortestPulseUs) {
    lastPulseUs = now;
    pulses = pulses + 1;
  }
  portEXIT_CRITICAL_ISR(&tachLock);
}

/** From the pulses since the last call. No reading until the tach has pulsed: a tach that isn't connected isn't a stopped engine. */
float engineRpm() {
  static uint32_t pulsesBefore = 0, pulseUsBefore = 0;
  static float rpm = NAN;
  portENTER_CRITICAL(&tachLock);
  const uint32_t count = pulses, last = lastPulseUs, now = micros();
  portEXIT_CRITICAL(&tachLock);
  const float perPulse = 60e6 / kPulsesPerTurn;
  const uint32_t silent = now - last;
  if (count && silent >= kStoppedUs) {
    rpm = 0;
  } else if (count != pulsesBefore) {
    const uint32_t took = last - pulseUsBefore;
    // The first pulse, or the first after a stop, has nothing to be timed from.
    if (pulsesBefore && took < kStoppedUs) rpm = perPulse * (count - pulsesBefore) / took;
  } else if (rpm > 0) {
    // Slowing down: it can't be going faster than one pulse in the time since the last.
    rpm = min(rpm, perPulse / silent);
  }
  pulsesBefore = count;
  pulseUsBefore = last;
  return rpm;
}

float volts(int pin, float divider) { return analogReadMilliVolts(pin) * divider / 1000; }

}  // namespace

void beginReadings() {
  logger.firmware("0.1.0").calculated(kCalculated);
  pinMode(kTachPin, INPUT);
  attachInterrupt(digitalPinToInterrupt(kTachPin), onTachPulse, FALLING);
}

void takeReadings(uint32_t now) {
  if (logger.due(1, now)) record(1, now, engineRpm(), volts(kWidebandPin, kWidebandDivider));
  if (logger.due(2, now)) record(2, now, volts(kBatteryPin, kBatteryDivider));
}

#endif
