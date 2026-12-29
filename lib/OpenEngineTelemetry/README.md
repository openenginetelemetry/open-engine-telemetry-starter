# Open Engine Telemetry for Arduino

Send an engine's readings, such as RPM, lambda or manifold pressure, in an open format that any app can read. It works over USB, to a file on an SD card, and over Bluetooth Low Energy on an ESP32.

It writes [Open Engine Telemetry](https://openenginetelemetry.org) 0.3, a draft that can still change.

```cpp
#include <OpenEngineTelemetry.h>
#include <OetRun.h>

const OetChannel kEngine[] = {OetChannel("engine.rpm", "rpm"), OetChannel("intake.map", "kPa")};
const OetStream kStreams[] = {OetStream(1, 50, kEngine)};  // stream 1, every 50 ms

OetDevice logger("Your name", "Your logger", kStreams);
OetWriter usb(logger);

float readRpm() { return NAN; }  // your sensors here; NAN is no reading
float readMap() { return NAN; }

void setup() {
  Serial.begin(115200);
  logger.begin(oetNextRun());
  usb.beginLive(Serial);
}

void loop() {
  const uint32_t now = millis();
  usb.poll(now);
  if (logger.due(1, now)) usb.sample(1, now, readRpm(), readMap());
}
```

What that prints is already a log. Save it to a file ending in `.oet`.

## Install

- **Arduino IDE:** Tools > Manage Libraries, then search for `OpenEngineTelemetry`. Or download [the library as a ZIP](https://github.com/openenginetelemetry/open-engine-telemetry-arduino/archive/refs/heads/main.zip), then Sketch > Include Library > Add .ZIP Library.
- **PlatformIO:** put the library's folder in your project's `lib/`.

## Name your readings

Take the id and unit from the [list of standard readings](https://openenginetelemetry.org/readings/): `OetChannel("engine.oil_pressure", "kPa")`. If yours isn't there, put it under a web domain you control and give it a name to show: `OetChannel("example.com/knock_level", "%", "Knock level")`.

| On a channel | What it does |
| --- | --- |
| `.range(0, 6000)` | The ends of a gauge. Readings beyond them are still sent |
| `.decimals(1)` | The most decimals in text. 3 if you don't say |
| `.position("bank 1")` | Which one it is, in the registry's words |
| `.source("wideband over CAN")` | What measured it |
| `.packed(OET_U16, 0.01)` | Fewer bytes over Bluetooth: a type, a scale and an offset. A 4-byte float if you don't say |
| `.json("\"states\":{\"0\":\"off\",\"1\":\"on\"}")` | Any other field of the format |

A stream is a group of channels read together. `OetStream(2, 1000, kSlow)` is stream 2, once a second. For one with no steady pace, use 0 and say how long a reading stays good: `OetStream(3, 0, kSwitches).stale(3000)`.

If a sensor gives a voltage, send the voltage and describe what it means. A wrong table can then be put right afterwards:

```cpp
const OetPoint kLambda[] = {{0.5, 0.578}, {4.5, 1.224}};
const OetCalculated kCalculated[] = {OetCalculated("mixture.lambda", "lambda", "input.voltage", kLambda)};
// in setup(), before begin(): logger.calculated(kCalculated);
```

## Send them

| To | Use |
| --- | --- |
| USB or a serial wire | `OetWriter`, with `beginLive(Serial)`, then `poll(now)` in `loop()`. Add `.checksums()` before it for a wire that can garble a line |
| A file | `OetWriter`, with `beginFile(file)`. Call `file.flush()` yourself every second or two |
| Bluetooth Low Energy, on an ESP32 | `#include <OetBle.h>`, then `OetBle phone(logger);`, `phone.begin("My logger")`, `phone.poll(now)` in `loop()`, and `phone.sample()` for every sample |
| Another radio | `OetPacker`, which makes the packets and leaves sending them to you |

`OetWriter` also writes `event(now, "mark")`, `clock(now, "2026-12-22T01:00:00Z")`, and any other line you have as JSON with `line()`.

## See it live

The starter project has [`logger.py`](https://github.com/openenginetelemetry/open-engine-telemetry-starter/blob/main/tools/logger.py), which shows what your board sends as live gauges in a terminal, over USB or Bluetooth, and can save it as a log. It runs on Mac, Windows, Linux and WSL. There's [a picture](https://github.com/openenginetelemetry/open-engine-telemetry-starter#logger-starter) on the starter's page.

## Good to know

- **No reading is `NAN`, never 0.** Infinity, and anything beyond ±4,294,967,040, is written as no reading too.
- **Every start needs another number** in `begin()`, so that a restart isn't taken for a gap. `oetNextRun()` gives one on an ESP32, or on an AVR board such as the Uno, where it uses the first 4 bytes of EEPROM.
- **The wrong number of readings in `sample()` writes a `fault` line** that says so, once, and no sample.
- **`poll()` reads the port,** and throws away everything but a `?`. If your sketch takes commands on the same port, leave `poll()` out, and call `describe()` every five seconds and for each `?`.
- **`dropWhenFull()` leaves a line out when the port is full,** and says how many were lost. Use it on an ESP32 after `Serial.setTxBufferSize(4096)`, so that a computer that stops reading can't hold up your sensors.
- **`OetBle` has no pairing,** takes one app at a time, and doesn't offer stored drives.
- **An SD card can stop for a moment.** The starter project shows how to write it from a task of its own.

## What has been tried

The tests run the library on a computer and read what it sends with the format's reference code. The USB example compiles for an Uno, and all three for an ESP32. On a real ESP32 it has sent readings over USB, and over Bluetooth to a Mac, in the starter project's demo. **It hasn't been tried on a real Uno, with a card or with a phone yet.** If you do, [tell us what happened](https://github.com/openenginetelemetry/open-engine-telemetry/discussions).

## Taking part

[CONTRIBUTING.md](CONTRIBUTING.md) says where to report a problem or send a fix. Report a security problem [privately](SECURITY.md).

Not connected with OpenTelemetry®. [Apache License 2.0](LICENSE).
