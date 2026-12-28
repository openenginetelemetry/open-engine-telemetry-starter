// Logs battery voltage to an SD card, on an ESP32 with a card reader on its usual SPI pins (chip select on 5).
// One file, drive.oet, which each start adds to. A card can stop for a moment to tidy itself, and this sketch waits for it.
// If you read sensors quickly, use the starter project instead: it reads them in one task and writes the card in another.
#include <OpenEngineTelemetry.h>
#include <OetRun.h>
#include <SD.h>
#include <SPI.h>

const int kCardSelectPin = 5;
const int kBatteryPin = 34;

const OetChannel kElectrical[] = {OetChannel("electrical.battery", "V").range(8, 16).decimals(2)};
const OetStream kStreams[] = {OetStream(1, 200, kElectrical)};

OetDevice logger("Example", "Battery logger", kStreams);
OetWriter card(logger);
File file;
uint32_t lastFlush;

// For a divider of 100k over 15k, which turns 16 V into 2.1 V. A car's supply also needs protection from spikes.
float batteryVolts() { return analogReadMilliVolts(kBatteryPin) * (115 / 15.0) / 1000; }

void setup() {
  Serial.begin(115200);
  logger.begin(oetNextRun());
  if (!SD.begin(kCardSelectPin) || !(file = SD.open("/drive.oet", FILE_APPEND))) {
    Serial.println("# No card, or it can't be written.");
    return;
  }
  card.beginFile(file);
}

void loop() {
  const uint32_t now = millis();
  if (!file) return;
  if (logger.due(1, now)) card.sample(1, now, batteryVolts());
  // So that a power cut loses two seconds at most.
  if (now - lastFlush >= 2000) {
    file.flush();
    lastFlush = now;
  }
}
