// Sends made-up readings over Bluetooth Low Energy and USB at once, from any ESP32 with Bluetooth Low Energy. Nothing to wire.
// The sketch is large: if it doesn't fit, choose "Huge APP" under Tools > Partition Scheme.
#include <OpenEngineTelemetry.h>
#include <OetBle.h>
#include <OetRun.h>

const OetChannel kEngine[] = {
    OetChannel("engine.rpm", "rpm").range(0, 6000).decimals(0).packed(OET_U16),
    OetChannel("intake.map", "kPa").range(20, 105).decimals(1).packed(OET_U16, 0.01),
};
const OetStream kStreams[] = {OetStream(1, 100, kEngine)};

OetDevice logger("Example", "Bluetooth demo", kStreams);
OetWriter usb(logger);
OetBle phone(logger);

void setup() {
  Serial.begin(115200);
  // Take simulated() out once the readings are real.
  logger.simulated().begin(oetNextRun());
  usb.beginLive(Serial);
  phone.begin("OET demo");
}

void loop() {
  const uint32_t now = millis();
  usb.poll(now);
  phone.poll(now);
  if (!logger.due(1, now)) return;
  const float swing = sin(now / 2000.0);
  const float rpm = 1600 + 800 * swing, map = 45 - 12 * swing;
  usb.sample(1, now, rpm, map);
  phone.sample(1, now, rpm, map);
}
