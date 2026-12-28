# Logger starter

Firmware for an engine data logger on an ESP32, to build your own board and sensors on. It reads engine speed, a wideband's output and battery voltage, and sends them three ways at once: over USB, over Bluetooth Low Energy, and to an SD card.

What it sends is [Open Engine Telemetry](https://openenginetelemetry.org), an open format, so you don't have to design one or write an app for it. The format is version 0.3, a draft that can still change.

![A terminal showing the starter's demo over Bluetooth: engine speed, wideband output, battery and lambda, each with its value now, a bar, its lowest and highest, and a small graph of the last few seconds.](tools/logger.png)

*Its live view, `tools/logger.py`, runs on Mac, Windows, Linux and WSL. These are the demo's made-up readings.*

## Try it with nothing wired

You need [PlatformIO](https://platformio.org/install) and any ESP32 dev board. The demo makes its readings up, and says so.

```bash
pio run -e demo -t upload
pio device monitor
```

You'll see a line that says what it measures, then a line for each sample:

```text
{"oet":"0.3","run":2220358959,"device":{"make":"Example","model":"Starter logger","firmware":"0.1.0"},"simulated":true,"streams":[…
[1,661,1897,3.013]
[2,661,13.92]
[1,711,1911,3.006]
```

That text is already a log. `tools/logger.py` shows it as live gauges, over USB or Bluetooth, and can save it. The same tool works on Mac, Windows, Linux and WSL. It needs Python 3.9 or later, and gets the rest itself the first time. Close the monitor first, because only one program can use the port.

```bash
python3 tools/logger.py usb --seconds 10 --save check.oet
python3 tools/logger.py bluetooth
```

| On | What to know |
| --- | --- |
| Windows | Type `py` in place of `python3` |
| Mac | Bluetooth works only from an app that is allowed to use it. Terminal asks the first time |
| WSL | WSL can't reach USB or Bluetooth, so the tool runs itself with Windows' Python. Install that from [python.org](https://www.python.org/downloads/). Load the firmware from Windows too |
| Linux | To use the port, your user may have to be in the `dialout` group |

Then open `check.oet` on the format's [Check a log](https://openenginetelemetry.org/check/) page. It reads the file in your browser and doesn't send it anywhere.

## Make it yours

To start a repository of your own, choose "Use this template" on [the starter's page](https://github.com/openenginetelemetry/open-engine-telemetry-starter).

1. Change the maker and model in `src/readings.cpp`, where it says `"Example", "Starter logger"`.
2. Read [HARDWARE.md](HARDWARE.md) before you wire anything to a car.
3. Set your pins, dividers and tach pulses in `src/board.h`.
4. Add your sensors in `src/readings.cpp`.
5. Build it with `pio run -e esp32 -t upload`, or `-e esp32-s3`.

Each start makes a new file on the card, `drive-0001.oet` and so on. Press the BOOT button to mark a moment.

**Working with a coding agent?** [AGENTS.md](AGENTS.md) tells it where things are, how to add a sensor and how to check the result. Ask for what you want, such as "add an oil pressure sensor on GPIO 33, 0.5 to 4.5 V for 0 to 100 psi".

## What has been tried

The tests compile it for an ESP32 and an ESP32-S3. The demo has also run on a real ESP32 with nothing wired, what it sent over USB passed the format's checker, and a Mac received every sample over Bluetooth. `tools/logger.py` has read it over USB and over Bluetooth on a Mac. On Windows and WSL it has only been tested without a board. **It hasn't been tried with a phone, a card, real sensors or in a car yet.** If you do, [tell us what happened](https://github.com/openenginetelemetry/open-engine-telemetry/discussions).

## Taking part

[CONTRIBUTING.md](CONTRIBUTING.md) says where to report a problem or send a fix. Report a security problem [privately](SECURITY.md).

## License

[Apache License 2.0](LICENSE). You can use it in closed and commercial products.

Not connected with OpenTelemetry®.
