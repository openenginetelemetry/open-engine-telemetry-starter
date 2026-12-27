// Open Engine Telemetry 0.3 for Arduino boards: say what a device measures, then send readings.
// OetDevice holds the description. OetWriter writes the text form, for USB or a file. OetPacker makes the Bluetooth form;
// OetBle.h connects it to an ESP32's radio. No heap, and nothing here waits. https://openenginetelemetry.org has the rules.
#pragma once
#include <Arduino.h>

#define OET_VERSION "0.3"
#define OET_SERVICE_UUID "af0f6710-90d1-4777-b219-2f6ac9ec0921"
#define OET_CONTROL_UUID "86dbd266-d491-483f-9528-80163081ee17"
#define OET_LIVE_UUID "e7cb02a3-b05c-4bb5-9b0b-ac8c52c2061c"

/** How a Bluetooth frame packs a reading. Text doesn't use it. */
enum OetType : uint8_t { OET_F32, OET_U8, OET_I8, OET_U16, OET_I16, OET_U32, OET_I32 };

/** The most streams one device can have. */
const uint8_t OET_MAX_STREAMS = 8;

/**
 * One thing measured. The id and unit come from registry.json, or go under a domain you control: "example.com/knock_level".
 * The rest is optional: OetChannel("engine.rpm", "rpm").range(0, 6000).decimals(0)
 */
struct OetChannel {
  const char *id_, *unit_, *name_, *position_ = nullptr, *source_ = nullptr, *json_ = nullptr;
  double min_ = NAN, max_ = NAN, scale_ = 1, offset_ = 0;
  OetType type_ = OET_F32;
  uint8_t decimals_ = 3;

  OetChannel(const char *id, const char *unit, const char *name = nullptr) : id_(id), unit_(unit), name_(name) {}
  /** Which one it is, in the registry's words: "left", "bank 1", "cylinder 3". */
  OetChannel &position(const char *p) { position_ = p; return *this; }
  /** What measured it, such as "wideband over CAN". */
  OetChannel &source(const char *s) { source_ = s; return *this; }
  /** The ends of a gauge. Readings beyond them are still sent. */
  OetChannel &range(double min, double max) { min_ = min; max_ = max; return *this; }
  /** The most decimals to write in text. 3 unless you say otherwise. */
  OetChannel &decimals(uint8_t n) { decimals_ = n; return *this; }
  /** Fewer bytes over Bluetooth: packed(OET_U16, 0.001) sends 2.5 V as 2500. A 4-byte float unless you say otherwise. */
  OetChannel &packed(OetType type, double scale = 1, double offset = 0) { type_ = type; scale_ = scale; offset_ = offset; return *this; }
  /** Any other fields, as JSON without the outer braces: "\"states\":{\"0\":\"off\",\"1\":\"warming up\"}" */
  OetChannel &json(const char *fields) { json_ = fields; return *this; }
};

/** Channels read together, at the same pace. */
struct OetStream {
  const OetChannel *channels_;
  const char *name_ = nullptr;
  uint32_t everyMs_, staleMs_ = 0;
  uint8_t id_, count_;

  /** everyMs is the time between samples; 0 for a stream with no steady pace, which should then have stale(). */
  template <size_t N>
  OetStream(uint8_t id, uint32_t everyMs, const OetChannel (&channels)[N]) : channels_(channels), everyMs_(everyMs), id_(id), count_(N) {
    static_assert(N <= 255, "A stream can have 255 channels.");
  }
  OetStream &name(const char *n) { name_ = n; return *this; }
  /** How long a reading stays good. You must then send a sample at least that often. */
  OetStream &stale(uint32_t ms) { staleMs_ = ms; return *this; }
};

struct OetPoint {
  double in, out;
};

/** What a raw reading means, by straight lines between points. It is described, never sent. */
struct OetCalculated {
  const char *id_, *unit_, *from_, *name_ = nullptr;
  const OetPoint *points_;
  uint8_t count_;
  bool clamp_ = false;

  template <size_t N>
  OetCalculated(const char *id, const char *unit, const char *from, const OetPoint (&points)[N]) : id_(id), unit_(unit), from_(from), points_(points), count_(N) {
    static_assert(N >= 2 && N <= 255, "A calculated channel needs 2 to 255 points.");
  }
  OetCalculated &name(const char *n) { name_ = n; return *this; }
  /** Beyond the points, hold the end value. Without this there is no reading there. */
  OetCalculated &clamp() { clamp_ = true; return *this; }
};

/** What this device is and measures. The arrays and text you give it must outlive it, so make them global. */
class OetDevice {
 public:
  template <size_t N>
  OetDevice(const char *make, const char *model, const OetStream (&streams)[N]) : make_(make), model_(model), streams_(streams), streamCount_(N) {
    static_assert(N <= OET_MAX_STREAMS, "A device can have OET_MAX_STREAMS streams.");
  }
  OetDevice &firmware(const char *version) { firmware_ = version; return *this; }
  OetDevice &hardware(const char *version) { hardware_ = version; return *this; }
  template <size_t N>
  OetDevice &calculated(const OetCalculated (&list)[N]) { calculated_ = list; calculatedCount_ = N; return *this; }
  /** Say so whenever the readings are made up: a demo or a bench source. */
  OetDevice &simulated(bool yes = true) { simulated_ = yes; return *this; }

  /** Call once in setup(), with a number that differs every time the board starts. OetRun.h has oetNextRun(). */
  void begin(uint32_t run) { run_ = run; begun_ = true; }
  bool begun() const { return begun_; }

  /** Whether it's time for a stream's next sample, by its everyMs. True once each time. */
  bool due(uint8_t streamId, uint32_t nowMs);

  /** The description as one line of JSON, without its newline. `clock` counts how often millis() has wrapped. */
  void describe(Print &out, bool forBluetooth = false, uint16_t clock = 0) const;
  /** The layout number in the Bluetooth description, made from everything in it but the run. */
  uint8_t layout(uint16_t clock = 0) const;

  /** A stream's place in the list, or -1. */
  int8_t indexOf(uint8_t streamId) const;
  const OetStream &at(uint8_t index) const { return streams_[index]; }

 private:
  void write(Print &out, bool forBluetooth, uint16_t clock, int layout) const;

  const char *make_, *model_, *firmware_ = nullptr, *hardware_ = nullptr;
  const OetStream *streams_;
  const OetCalculated *calculated_ = nullptr;
  uint32_t run_ = 0;
  uint32_t lastDue_[OET_MAX_STREAMS] = {};
  uint8_t streamCount_, calculatedCount_ = 0, started_ = 0;
  bool simulated_ = false, begun_ = false;
};

/** Writes the text form, a line at a time. Use one for each place it goes. What it writes over USB is already a log. */
class OetWriter {
 public:
  explicit OetWriter(const OetDevice &device) : device_(device) {}

  /** To a computer or phone: describes the device now, every five seconds, and when a "?" arrives. Call poll() in loop(). */
  void beginLive(Stream &port);
  /** To a file, opened for appending. Call its flush() yourself every second or two. */
  void beginFile(Print &file);
  void end() { out_ = nullptr; in_ = nullptr; }

  /** End every line with a checksum, for a plain serial wire that can garble one. Call before beginLive(). */
  OetWriter &checksums(bool yes = true) { sums_ = yes; return *this; }
  /**
   * Leave a whole line out when the port has no room for it, so that a computer that stops reading can't hold up the sensors.
   * A "fault" line then says how many samples were lost. The port's send buffer must hold the description: call this only
   * where you can make it that large, as with Serial.setTxBufferSize() on an ESP32.
   */
  OetWriter &dropWhenFull(bool yes = true) { drop_ = yes; return *this; }

  /** Repeats the description when it is due. It reads what arrives at the port, and throws away all but a "?". */
  void poll(uint32_t nowMs);
  void describe();

  /**
   * One sample: the stream, the time from millis(), then a reading for each of its channels, in order.
   * NAN is no reading; never send 0 for one. False when nothing was written. The wrong number of readings writes a "fault" line.
   */
  template <typename... Readings>
  bool sample(uint8_t streamId, uint32_t ms, Readings... readings) {
    static_assert(sizeof...(readings) > 0, "sample() needs the stream, the time, then a reading for each channel.");
    const double values[] = {static_cast<double>(readings)...};
    return sampleArray(streamId, ms, values, sizeof...(readings));
  }
  bool sampleArray(uint8_t streamId, uint32_t ms, const double *values, size_t count);

  /** Something that happened: "mark", "note", "change", "fault", "pull", or "example.com/lap" under your own domain. */
  bool event(uint32_t ms, const char *type, const char *text = nullptr, uint32_t durationMs = 0);
  /** Samples your own code had to drop, from the first one's time to the last one's. */
  bool lost(uint32_t firstMs, uint32_t lastMs, uint32_t count);
  /** What the real time was at `ms`: "2026-12-22T01:00:00Z". */
  bool clock(uint32_t ms, const char *utc, bool estimated = false);
  /** Any other line, already JSON: a "log" or "setup" line, or one of your own. */
  bool line(const char *json);

 private:
  template <typename Body>
  bool put(const Body &body);
  bool ready();
  void complain(uint8_t streamId, size_t count, int8_t index, uint32_t ms);

  const OetDevice &device_;
  Print *out_ = nullptr;
  Stream *in_ = nullptr;
  uint32_t last_[OET_MAX_STREAMS] = {};
  uint32_t newest_ = 0, describedMs_ = 0, lostFirst_ = 0, lostLast_ = 0, lost_ = 0;
  uint16_t clock_ = 0;
  uint8_t seen_ = 0;
  bool sums_ = false, drop_ = false, described_ = false, complained_ = false, warned_ = false;
};

/** Makes the bytes of the Bluetooth form, whatever radio sends them. It answers for a device that stores no drives. */
class OetPacker {
 public:
  explicit OetPacker(const OetDevice &device) : device_(device) {}
  /** After the device's begin(). */
  void begin() { layout_ = device_.layout(clock_); }

  /**
   * One sample as a Live notification. `room` is the connection's MTU less 3. Returns its length, or 0 when it can't be sent.
   * Call it for every sample taken, sent or not: that is how an app sees a gap.
   */
  size_t frame(uint8_t streamId, uint32_t ms, const double *values, size_t count, uint8_t *out, size_t room);

  /** What an app wrote to Control. It replaces an answer still being sent. */
  void command(const uint8_t *bytes, size_t length);
  /** The next Control notification to send, or 0 when there is none. Call answered() once it is sent. */
  size_t answer(uint8_t *out, size_t room);
  void answered();
  /** Forget an answer still being sent, as when the app disconnects. */
  void reset() { op_ = 0; }

 private:
  const OetDevice &device_;
  uint32_t from_ = 0, newest_ = 0;
  uint16_t sequence_[OET_MAX_STREAMS] = {};
  uint16_t clock_ = 0, sending_ = 0;
  uint8_t layout_ = 0, op_ = 0, result_ = 0;
  bool finished_ = false, any_ = false;
};
