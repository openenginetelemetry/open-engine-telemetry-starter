#include "card.h"

#include <Preferences.h>
#include <SD.h>
#include <SPI.h>

#include "board.h"
#include "record.h"

namespace {

struct Sample {
  uint32_t ms;
  uint8_t stream, count;
  double values[kMostChannels];
};

const uint32_t kFlushMs = 2000;   // a power cut loses this much at most
const uint32_t kRetryMs = 5000;   // how often to look for a card when there is none

QueueHandle_t samples, marks;
portMUX_TYPE lossLock = portMUX_INITIALIZER_UNLOCKED;
uint32_t lost = 0, lostFirst = 0, lostLast = 0;

OetWriter writer(logger);
File file;

/** A new file for each start: drive-0001.oet, drive-0002.oet and so on. */
bool openFile() {
  SPI.begin(kCardClockPin, kCardMisoPin, kCardMosiPin, kCardSelectPin);
  if (!SD.begin(kCardSelectPin)) {
    SD.end();
    return false;
  }
  Preferences kept;
  kept.begin("logger");
  uint32_t number = kept.getUInt("drive", 0);
  char path[24];
  do snprintf(path, sizeof path, "/drive-%04lu.oet", static_cast<unsigned long>(++number));
  while (SD.exists(path));
  kept.putUInt("drive", number);
  file = SD.open(path, FILE_WRITE);
  if (!file) {
    SD.end();
    return false;
  }
  writer.beginFile(file);
  // Its own id, so that an app that opens this log twice knows it is one.
  char line[48];
  snprintf(line, sizeof line, "{\"log\":{\"id\":\"%08lx%08lx\"}}", static_cast<unsigned long>(esp_random()), static_cast<unsigned long>(esp_random()));
  writer.line(line);
  return true;
}

void closeFile() {
  writer.end();
  file.close();
  SD.end();
}

void writeLoss() {
  portENTER_CRITICAL(&lossLock);
  const uint32_t count = lost, first = lostFirst, last = lostLast;
  lost = 0;
  portEXIT_CRITICAL(&lossLock);
  if (count) writer.lost(first, last, count);
}

void cardTask(void *) {
  uint32_t lastTry = millis(), lastFlush = lastTry;
  bool open = openFile();
  for (;;) {
    Sample s;
    uint32_t mark;
    const bool got = xQueueReceive(samples, &s, pdMS_TO_TICKS(200)) == pdTRUE;
    if (!open) {
      while (xQueueReceive(marks, &mark, 0) == pdTRUE) {
      }
      if (millis() - lastTry < kRetryMs) continue;
      open = openFile();
      lastTry = millis();
      continue;
    }
    writeLoss();
    if (got) writer.sampleArray(s.stream, s.ms, s.values, s.count);
    while (xQueueReceive(marks, &mark, 0) == pdTRUE) writer.event(mark, "mark");
    if (millis() - lastFlush >= kFlushMs) {
      file.flush();
      lastFlush = millis();
    }
    // Taken out, or full. Look for a card again later.
    if (file.getWriteError()) {
      closeFile();
      open = false;
      lastTry = millis();
    }
  }
}

}  // namespace

void beginCard() {
  samples = xQueueCreate(128, sizeof(Sample));
  marks = xQueueCreate(8, sizeof(uint32_t));
  xTaskCreatePinnedToCore(cardTask, "card", 8192, nullptr, 1, nullptr, 0);
}

void toCard(uint8_t stream, uint32_t ms, const double *values, size_t count) {
  Sample s = {ms, stream, static_cast<uint8_t>(count), {}};
  memcpy(s.values, values, count * sizeof *values);
  if (xQueueSend(samples, &s, 0) == pdTRUE) return;
  Sample oldest;
  if (xQueueReceive(samples, &oldest, 0) == pdTRUE) {
    portENTER_CRITICAL(&lossLock);
    if (!lost++) lostFirst = oldest.ms;
    lostLast = oldest.ms;
    portEXIT_CRITICAL(&lossLock);
  }
  xQueueSend(samples, &s, 0);
}

void markOnCard(uint32_t ms) { xQueueSend(marks, &ms, 0); }
