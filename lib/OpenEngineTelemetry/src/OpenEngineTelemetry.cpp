#include "OpenEngineTelemetry.h"

#include <math.h>
#include <string.h>

namespace {

const uint32_t kHalf = 0x80000000UL;
const uint32_t kDescribeEveryMs = 5000;
const uint8_t kFrameHeader = 8, kChunkHeader = 9;
enum : uint8_t { kDescribe = 1, kList = 2, kDescribeLog = 3, kPlay = 4, kStop = 5 };
enum : uint8_t { kDone = 0, kBadCommand = 1, kNoSuchLog = 2 };

/** Keeps the part of what is printed that falls in a window, and the length and a hash of all of it. */
class Window : public Print {
 public:
  Window(uint8_t *to = nullptr, uint32_t from = 0, uint32_t room = 0) : to_(to), from_(from), room_(room) {}
  size_t write(uint8_t b) override {
    if (length >= from_ && length - from_ < room_) to_[length - from_] = b;
    length++;
    hash = (hash ^ b) * 16777619UL;
    return 1;
  }
  using Print::write;
  uint32_t length = 0, hash = 2166136261UL;

 private:
  uint8_t *to_;
  uint32_t from_, room_;
};

/** Passes text on in small blocks, and keeps its checksum. */
class Summing : public Print {
 public:
  explicit Summing(Print &out) : out_(out) {}
  size_t write(uint8_t b) override {
    sum ^= b;
    block_[used_++] = b;
    if (used_ == sizeof block_) send();
    return 1;
  }
  using Print::write;
  void send() {
    if (used_) out_.write(block_, used_);
    used_ = 0;
  }
  uint8_t sum = 0;

 private:
  Print &out_;
  uint8_t block_[32];
  uint8_t used_ = 0;
};

/** A number with no more decimals than it needs. Arduino prints "nan", "inf" and "ovf", which aren't JSON: those are null. */
void number(Print &out, double v, uint8_t most) {
  if (isnan(v) || isinf(v) || fabs(v) > 4294967040.0) {
    out.print(F("null"));
    return;
  }
  uint8_t d = 0;
  double scaled = fabs(v);
  while (d < most && fabs(scaled - floor(scaled + 0.5)) > scaled * 5e-7) {
    scaled *= 10;
    d++;
  }
  out.print(v, d);
}

void quoted(Print &out, const char *text) {
  out.print('"');
  for (; *text; text++) {
    const uint8_t c = *text;
    if (c == '"' || c == '\\') out.print('\\');
    if (c < 0x20) {
      out.print(c < 0x10 ? F("\\u000") : F("\\u001"));
      out.print("0123456789abcdef"[c & 15]);
    } else {
      out.write(c);
    }
  }
  out.print('"');
}

/** ,"key":"text" when there is any. */
void field(Print &out, const __FlashStringHelper *key, const char *text) {
  if (!text) return;
  out.print(key);
  quoted(out, text);
}

void field(Print &out, const __FlashStringHelper *key, double v) {
  out.print(key);
  number(out, v, 10);
}

const __FlashStringHelper *typeName(OetType t) {
  switch (t) {
    case OET_U8: return F("u8");
    case OET_I8: return F("i8");
    case OET_U16: return F("u16");
    case OET_I16: return F("i16");
    case OET_U32: return F("u32");
    case OET_I32: return F("i32");
    default: return F("f32");
  }
}

uint8_t typeSize(OetType t) { return t == OET_U8 || t == OET_I8 ? 1 : t == OET_U16 || t == OET_I16 ? 2 : 4; }

void little(uint8_t *to, uint32_t v, uint8_t bytes) {
  for (uint8_t i = 0; i < bytes; i++) to[i] = v >> (8 * i);
}

uint32_t unlittle(const uint8_t *from) { return from[0] | static_cast<uint32_t>(from[1]) << 8 | static_cast<uint32_t>(from[2]) << 16 | static_cast<uint32_t>(from[3]) << 24; }

/** A reading as its type's bits. Each type keeps one number for no reading; a reading too big is the nearest that fits. */
uint32_t pack(const OetChannel &c, double v) {
  const bool none = isnan(v) || isinf(v);
  if (c.type_ == OET_F32) {
    const float f = none ? NAN : static_cast<float>((v - c.offset_) / c.scale_);
    uint32_t bits;
    memcpy(&bits, &f, sizeof bits);
    return bits;
  }
  const uint8_t bits = typeSize(c.type_) * 8;
  const uint32_t all = 0xffffffffUL >> (32 - bits);
  const double raw = none ? 0 : floor((v - c.offset_) / c.scale_ + 0.5);
  if (c.type_ == OET_U8 || c.type_ == OET_U16 || c.type_ == OET_U32) {
    if (none) return all;
    return raw <= 0 ? 0 : raw >= all ? all - 1 : static_cast<uint32_t>(raw);
  }
  const uint32_t top = all >> 1;
  if (none) return top + 1;
  if (raw >= top) return top;
  if (-raw >= top) return (0 - top) & all;
  return static_cast<uint32_t>(static_cast<int32_t>(raw)) & all;
}

}  // namespace

// ---- OetDevice

int8_t OetDevice::indexOf(uint8_t streamId) const {
  for (uint8_t i = 0; i < streamCount_; i++)
    if (streams_[i].id_ == streamId) return i;
  return -1;
}

bool OetDevice::due(uint8_t streamId, uint32_t nowMs) {
  const int8_t i = indexOf(streamId);
  if (i < 0 || !streams_[i].everyMs_) return false;
  const uint32_t every = streams_[i].everyMs_, late = nowMs - lastDue_[i];
  const uint8_t bit = 1 << i;
  if ((started_ & bit) && late < every) return false;
  // Keep to the beat, unless a whole one was missed: then leave the gap and start again from now.
  lastDue_[i] = (started_ & bit) && late < 2 * every ? lastDue_[i] + every : nowMs;
  started_ |= bit;
  return true;
}

void OetDevice::describe(Print &out, bool forBluetooth, uint16_t clock) const { write(out, forBluetooth, clock, forBluetooth ? layout(clock) : -1); }

uint8_t OetDevice::layout(uint16_t clock) const {
  Window all;
  write(all, true, clock, -2);
  return (all.hash ^ all.hash >> 8 ^ all.hash >> 16 ^ all.hash >> 24) + clock;
}

/** `layout` is -1 for none, and -2 to leave out both it and the run, for working it out. */
void OetDevice::write(Print &out, bool forBluetooth, uint16_t clock, int layout) const {
  out.print(F("{\"oet\":\"" OET_VERSION "\""));
  if (layout != -2) {
    out.print(F(",\"run\":"));
    // A clock that wraps to zero is a new run. Text, so that it can't be the number of the next start.
    if (clock) out.print('"');
    out.print(static_cast<unsigned long>(run_));
    if (clock) {
      out.print('-');
      out.print(static_cast<unsigned long>(clock));
      out.print('"');
    }
  }
  if (layout >= 0) {
    out.print(F(",\"layout\":"));
    out.print(layout);
  }
  out.print(F(",\"device\":{\"make\":"));
  quoted(out, make_);
  field(out, F(",\"model\":"), model_);
  field(out, F(",\"hardware\":"), hardware_);
  field(out, F(",\"firmware\":"), firmware_);
  out.print('}');
  if (simulated_) out.print(F(",\"simulated\":true"));
  out.print(F(",\"streams\":["));
  for (uint8_t i = 0; i < streamCount_; i++) {
    const OetStream &s = streams_[i];
    if (i) out.print(',');
    out.print(F("{\"id\":"));
    out.print(static_cast<unsigned long>(s.id_));
    field(out, F(",\"name\":"), s.name_);
    if (s.everyMs_) field(out, F(",\"everyMs\":"), s.everyMs_);
    if (s.staleMs_) field(out, F(",\"staleMs\":"), s.staleMs_);
    out.print(F(",\"channels\":["));
    for (uint8_t k = 0; k < s.count_; k++) {
      const OetChannel &c = s.channels_[k];
      if (k) out.print(',');
      out.print(F("{\"id\":"));
      quoted(out, c.id_);
      field(out, F(",\"unit\":"), c.unit_);
      field(out, F(",\"name\":"), c.name_);
      field(out, F(",\"position\":"), c.position_);
      field(out, F(",\"source\":"), c.source_);
      if (!isnan(c.min_)) field(out, F(",\"min\":"), c.min_);
      if (!isnan(c.max_)) field(out, F(",\"max\":"), c.max_);
      if (forBluetooth) {
        out.print(F(",\"type\":\""));
        out.print(typeName(c.type_));
        out.print('"');
        if (c.scale_ != 1) field(out, F(",\"scale\":"), c.scale_);
        if (c.offset_ != 0) field(out, F(",\"offset\":"), c.offset_);
      }
      if (c.json_) {
        out.print(',');
        out.print(c.json_);
      }
      out.print('}');
    }
    out.print(F("]}"));
  }
  out.print(']');
  if (calculatedCount_) {
    out.print(F(",\"calculated\":["));
    for (uint8_t i = 0; i < calculatedCount_; i++) {
      const OetCalculated &c = calculated_[i];
      if (i) out.print(',');
      out.print(F("{\"id\":"));
      quoted(out, c.id_);
      field(out, F(",\"unit\":"), c.unit_);
      field(out, F(",\"name\":"), c.name_);
      field(out, F(",\"from\":"), c.from_);
      if (c.clamp_) out.print(F(",\"outside\":\"clamp\""));
      out.print(F(",\"points\":["));
      for (uint8_t k = 0; k < c.count_; k++) {
        out.print(k ? F(",[") : F("["));
        number(out, c.points_[k].in, 6);
        out.print(',');
        number(out, c.points_[k].out, 6);
        out.print(']');
      }
      out.print(F("]}"));
    }
    out.print(']');
  }
  out.print('}');
}

// ---- OetWriter

/** One line, whole or not at all. */
template <typename Body>
bool OetWriter::put(const Body &body) {
  if (!out_) return false;
  if (drop_) {
    Window measured;
    body(measured);
    const int room = out_->availableForWrite();
    if (room < 0 || static_cast<uint32_t>(room) < measured.length + (sums_ ? 4 : 1)) return false;
  }
  Summing to(*out_);
  body(to);
  if (sums_) {
    const uint8_t sum = to.sum;
    to.print('*');
    to.print("0123456789ABCDEF"[sum >> 4]);
    to.print("0123456789ABCDEF"[sum & 15]);
  }
  to.print('\n');
  to.send();
  return true;
}

void OetWriter::beginLive(Stream &port) {
  beginFile(port);
  in_ = &port;
}

void OetWriter::beginFile(Print &file) {
  out_ = &file;
  in_ = nullptr;
  seen_ = 0;
  lost_ = 0;
  described_ = complained_ = warned_ = false;
  // The file may end in half a line, and a port may have sent anything while the board started.
  out_->print('\n');
  describe();
}

/** Whether samples can be written: they can't be read without a description first. */
bool OetWriter::ready() {
  if (!described_) describe();
  return described_;
}

void OetWriter::describe() {
  if (!out_) return;
  if (!device_.begun()) {
    if (!warned_) out_->print(F("# Nothing is sent until the OetDevice's begin(run) is called.\n"));
    warned_ = true;
    return;
  }
  // When there is no room for it now, poll() tries again.
  if (put([this](Print &to) { device_.describe(to, false, clock_); })) {
    described_ = true;
    describedMs_ = millis();
  }
}

void OetWriter::poll(uint32_t nowMs) {
  if (!out_ || !in_) return;
  bool asked = !described_;
  for (uint8_t i = 0; i < 64 && in_->available() > 0; i++)
    if (in_->read() == '?') asked = true;
  // describe() reads the clock itself, so its time can be just after nowMs.
  const uint32_t since = nowMs - describedMs_;
  if (asked || (since >= kDescribeEveryMs && since < kHalf)) describe();
}

void OetWriter::complain(uint8_t streamId, size_t count, int8_t index, uint32_t ms) {
  if (complained_) return;
  complained_ = put([&](Print &to) {
    to.print(F("{\"event\":{\"t\":"));
    to.print(static_cast<unsigned long>(ms));
    to.print(F(",\"type\":\"fault\",\"text\":\"Firmware mistake: stream "));
    to.print(static_cast<unsigned long>(streamId));
    if (index < 0) {
      to.print(F(" isn't in the description\"}}"));
      return;
    }
    to.print(F(" has "));
    to.print(static_cast<unsigned long>(device_.at(index).count_));
    to.print(F(" channels, but was given "));
    to.print(static_cast<unsigned long>(count));
    to.print(F(" readings\"}}"));
  });
}

bool OetWriter::sampleArray(uint8_t streamId, uint32_t ms, const double *values, size_t count) {
  if (!out_) return false;
  const int8_t i = device_.indexOf(streamId);
  if (seen_) {
    // millis() goes back to zero after 49.7 days. That is a new run, and a sample from before it that comes late has no place.
    if (ms < newest_ && newest_ - ms > kHalf) {
      clock_++;
      seen_ = 0;
      described_ = false;
    } else if (ms > newest_ && ms - newest_ > kHalf) {
      return false;
    }
  }
  if (!ready()) return false;
  if (i < 0 || count != device_.at(i).count_) {
    complain(streamId, count, i, ms);
    return false;
  }
  const uint8_t bit = 1 << i;
  // Within a run each stream's time must rise.
  if ((seen_ & bit) && ms <= last_[i]) return false;
  if (!seen_ || ms > newest_) newest_ = ms;
  seen_ |= bit;
  last_[i] = ms;
  if (lost_ && lost(lostFirst_, lostLast_, lost_)) lost_ = 0;
  const bool sent = !lost_ && put([&](Print &to) {
    to.print('[');
    to.print(static_cast<unsigned long>(streamId));
    to.print(',');
    to.print(static_cast<unsigned long>(ms));
    for (size_t k = 0; k < count; k++) {
      to.print(',');
      number(to, values[k], device_.at(i).channels_[k].decimals_);
    }
    to.print(']');
  });
  if (!sent) {
    if (!lost_) lostFirst_ = ms;
    lostLast_ = ms;
    lost_++;
  }
  return sent;
}

bool OetWriter::event(uint32_t ms, const char *type, const char *text, uint32_t durationMs) {
  return ready() && put([&](Print &to) {
    to.print(F("{\"event\":{\"t\":"));
    to.print(static_cast<unsigned long>(ms));
    field(to, F(",\"type\":"), type);
    if (durationMs) {
      to.print(F(",\"durationMs\":"));
      to.print(static_cast<unsigned long>(durationMs));
    }
    field(to, F(",\"text\":"), text);
    to.print(F("}}"));
  });
}

bool OetWriter::lost(uint32_t firstMs, uint32_t lastMs, uint32_t count) {
  return ready() && put([&](Print &to) {
    to.print(F("{\"event\":{\"t\":"));
    to.print(static_cast<unsigned long>(firstMs));
    to.print(F(",\"type\":\"fault\""));
    if (lastMs != firstMs) {
      to.print(F(",\"durationMs\":"));
      to.print(static_cast<unsigned long>(lastMs - firstMs));
    }
    to.print(F(",\"text\":\"Samples lost: "));
    to.print(static_cast<unsigned long>(count));
    to.print(F("\"}}"));
  });
}

bool OetWriter::clock(uint32_t ms, const char *utc, bool estimated) {
  return ready() && put([&](Print &to) {
    to.print(F("{\"clock\":{\"t\":"));
    to.print(static_cast<unsigned long>(ms));
    field(to, F(",\"utc\":"), utc);
    if (estimated) to.print(F(",\"estimated\":true"));
    to.print(F("}}"));
  });
}

bool OetWriter::line(const char *json) {
  return ready() && put([&](Print &to) { to.print(json); });
}

// ---- OetPacker

size_t OetPacker::frame(uint8_t streamId, uint32_t ms, const double *values, size_t count, uint8_t *out, size_t room) {
  const int8_t i = device_.indexOf(streamId);
  if (i < 0 || count != device_.at(i).count_) return 0;
  // millis() went back to zero: another run, so another layout, which makes the app ask for the description again.
  if (any_ && ms < newest_ && newest_ - ms > kHalf) {
    clock_++;
    layout_ = device_.layout(clock_);
    newest_ = ms;
  }
  if (!any_ || ms > newest_) newest_ = ms;
  any_ = true;
  const uint16_t sequence = sequence_[i]++;
  const OetStream &s = device_.at(i);
  size_t length = kFrameHeader;
  for (uint8_t k = 0; k < s.count_; k++) length += typeSize(s.channels_[k].type_);
  if (length > room) return 0;
  out[0] = streamId;
  out[1] = layout_;
  little(out + 2, sequence, 2);
  little(out + 4, ms, 4);
  uint8_t *at = out + kFrameHeader;
  for (uint8_t k = 0; k < s.count_; k++) {
    const uint8_t size = typeSize(s.channels_[k].type_);
    little(at, pack(s.channels_[k], values[k]), size);
    at += size;
  }
  return length;
}

void OetPacker::command(const uint8_t *bytes, size_t length) {
  if (!length) return;
  op_ = bytes[0] & 0x7f;
  from_ = 0;
  result_ = kBadCommand;
  if (length != 9) return;
  from_ = unlittle(bytes + 5);
  // This device stores no drives: its list is empty, and there is nothing to describe or play.
  if (op_ == kDescribeLog || op_ == kPlay) result_ = kNoSuchLog;
  if (op_ == kStop) result_ = kDone;
  if (op_ == kDescribe || op_ == kList) result_ = 0xff;
}

size_t OetPacker::answer(uint8_t *out, size_t room) {
  if (!op_ || room <= kChunkHeader) return 0;
  if (result_ == 0xff) {
    Window part(out + kChunkHeader, from_, room - kChunkHeader);
    if (op_ == kDescribe) device_.describe(part, true, clock_);
    else part.print(F("{\"logs\":[]}"));
    if (from_ < part.length) {
      const uint32_t left = part.length - from_;
      sending_ = left < room - kChunkHeader ? left : room - kChunkHeader;
      finished_ = sending_ == left;
      out[0] = op_;
      little(out + 1, from_, 4);
      little(out + 5, part.length, 4);
      return kChunkHeader + sending_;
    }
    result_ = kBadCommand;
  }
  out[0] = op_ | 0x80;
  out[1] = result_;
  finished_ = true;
  return 2;
}

void OetPacker::answered() {
  if (finished_) op_ = 0;
  else from_ += sending_;
  finished_ = false;
}
