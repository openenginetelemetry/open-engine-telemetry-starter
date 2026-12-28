// A logger that speaks Open Engine Telemetry: it sends its readings over USB and Bluetooth, and saves them on an SD card.
// readings.cpp has what it measures, and board.h has its pins. This file and card.cpp need no change for a new sensor.
#include <OetBle.h>
#include <OetRun.h>
#include <OpenEngineTelemetry.h>
#include <esp_log.h>

#include "board.h"
#include "card.h"
#include "record.h"

OetWriter usb(logger);
OetBle phone(logger);

void recordArray(uint8_t stream, uint32_t ms, const double *values, size_t count) {
  usb.sampleArray(stream, ms, values, count);
  phone.sampleArray(stream, ms, values, count);
  toCard(stream, ms, values, count);
}

void checkMarkButton(uint32_t now) {
  static bool wasDown = false;
  static uint32_t changed = 0;
  const bool down = digitalRead(kMarkPin) == LOW;
  if (down == wasDown || now - changed < 50) return;
  wasDown = down;
  changed = now;
  if (!down) return;
  usb.event(now, "mark");
  markOnCard(now);
}

void setup() {
  // The chip's own messages go to the port that carries the log, so keep them out. platformio.ini does the same for Arduino's.
  esp_log_level_set("*", ESP_LOG_NONE);
  // Room for the whole description, so that a computer that stops reading can't hold up the sensors.
  Serial.setTxBufferSize(4096);
  Serial.begin(115200);
  pinMode(kMarkPin, INPUT_PULLUP);
  beginReadings();
  logger.begin(oetNextRun());
  usb.dropWhenFull().beginLive(Serial);
  phone.begin("Starter logger");
  beginCard();
}

void loop() {
  const uint32_t now = millis();
  takeReadings(now);
  usb.poll(now);
  phone.poll(now);
  checkMarkButton(now);
  delay(1);
}
