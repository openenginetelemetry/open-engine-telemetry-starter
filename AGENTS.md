# Instructions for coding agents

This is the firmware for an engine data logger on an ESP32. It writes Open Engine Telemetry, an open format, so that any app that reads the format can use the logger. Keep it that way: don't invent another packet, CSV or JSON layout.

## Where things are

| File | What it is |
| --- | --- |
| `src/readings.cpp` | What is measured, and how each sensor is read. Most changes are here only |
| `src/board.h` | Pins, dividers and tach pulses per turn |
| `src/main.cpp`, `src/card.cpp` | Sending to USB, Bluetooth and the SD card. A new sensor needs no change here |
| `tools/logger.py` | Shows and saves what the board sends, over USB or Bluetooth |
| `HARDWARE.md` | What the board has to have around the ESP32. Read it before drawing a schematic |
| `lib/OpenEngineTelemetry/` | The library. Its README has every call. Don't edit it here |

## Add a sensor

1. Look for its name in the [registry](https://openenginetelemetry.org/registry.json). If it is there, use that id and exactly that unit, and convert the reading to it: kPa, degC, lambda.
2. If it isn't there, name it under a web domain the owner controls, such as `example.com/knock_level`, and give it a name to show. Ask the owner for the domain. Never make up an id without a domain.
3. In `src/readings.cpp`, add an `OetChannel` to a stream, and its reading in the same place in that stream's `record()` call. Give a sensor with another pace a stream of its own.
4. Add made-up readings for it to the `SIMULATED` part too.
5. A new pin goes in `src/board.h` and in the table in `HARDWARE.md`.

## Rules that are easy to break

- **No reading is `NAN`, never 0.** A failed or unplugged sensor is `NAN`. A stopped engine is 0 rpm.
- **Send lambda, not AFR.** If a sensor gives a voltage, send the voltage as `input.voltage` and say what it means in `kCalculated`, from its maker's manual. Don't guess the numbers.
- **Never wait in `loop()`.** No `delay()` beyond the one there, and no waiting for a sensor, the card or the network. Work that waits goes in a task of its own, as the card does.
- **Don't print anything else on `Serial`.** It carries the log. For a message, use `usb.event(now, "fault", "text")`, or start the line with `#`.
- **`logger.begin()` needs a number that differs at every start.** `oetNextRun()` gives one.
- **Made-up readings say so,** with `logger.simulated()`. Never leave them in for a real sensor.
- **`packed()` is for Bluetooth.** Choose a type and scale that hold the sensor's whole range. Without it a reading is a 4-byte float, which always works.
- This is Open Engine Telemetry, not OpenTelemetry, which is for monitoring software.

## Check your work

```bash
pio run -e esp32 -e esp32-s3 -e demo
```

With a board connected, save ten seconds of what it sends and check it against the format:

```bash
pio run -e demo -t upload
python3 tools/logger.py usb --seconds 10 --save check.oet
```

On Windows it's `py`, not `python3`. It ends with how many samples came and how many were lost. To test Bluetooth, use `bluetooth` in place of `usb`. On a Mac a person has to run that in Terminal, because macOS keeps Bluetooth from most programs an agent starts.

Then run the format's checker, which needs Node 22 or later:

```bash
npx open-engine-telemetry check.oet
```

It should print `ok`. A line of type `fault` in the file that starts "Firmware mistake" means that a `record()` call doesn't match its stream.

Say what you tested on a real board, and what you only compiled. Before you write anything beyond this, such as a drive's setup, warning limits or another connection, read the [specification](https://openenginetelemetry.org/spec.md).
