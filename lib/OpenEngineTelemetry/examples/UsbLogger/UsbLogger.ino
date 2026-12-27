// The smallest logger: two readings over USB, on an Arduino Uno, Nano or ESP32. Save what it prints to a file ending in .oet.
#include <OpenEngineTelemetry.h>
#include <OetRun.h>

#if defined(ESP32)
const int kWidebandPin = 34;
// The ESP32's inputs take 3.3 V at most. This is for a divider of 15k over 10k, which turns the gauge's 5 V into 2 V.
float widebandVolts() { return analogReadMilliVolts(kWidebandPin) * 2.5 / 1000; }
#else
const int kWidebandPin = A0;
float widebandVolts() { return analogRead(kWidebandPin) * 5.0 / 1023; }
#endif

// Put your tach reading here. NAN is no reading; a stopped engine is 0.
float readRpm() { return NAN; }

const OetChannel kEngine[] = {
    OetChannel("engine.rpm", "rpm").range(0, 6000).decimals(0),
    OetChannel("input.voltage", "V", "Wideband output"),
};
const OetStream kStreams[] = {OetStream(1, 50, kEngine)};  // stream 1, every 50 ms

// What the volts mean, from the gauge's manual. The raw volts are what gets logged.
const OetPoint kLambda[] = {{0.5, 0.578}, {4.5, 1.224}};
const OetCalculated kCalculated[] = {OetCalculated("mixture.lambda", "lambda", "input.voltage", kLambda)};

OetDevice logger("Example", "Two-reading logger", kStreams);
OetWriter usb(logger);

void setup() {
  Serial.begin(115200);
  logger.calculated(kCalculated).begin(oetNextRun());
  usb.beginLive(Serial);
}

void loop() {
  const uint32_t now = millis();
  usb.poll(now);
  if (logger.due(1, now)) usb.sample(1, now, readRpm(), widebandVolts());
}
