"""Watch what the logger sends, live, and save it as a log.

    python logger.py                                  asks what to connect to
    python logger.py usb                              finds the board by itself
    python logger.py usb COM3 --seconds 10 --save check.oet
    python logger.py bluetooth --save drive.oet

Ctrl+C stops it. The first run puts what it needs in a folder beside this file. Needs Python 3.9 or later.
"""
import argparse
import asyncio
import contextlib
import json
import math
import os
import platform
import shutil
import struct
import subprocess
import sys
import time
from collections import deque
from pathlib import Path

HERE = Path(__file__).resolve().parent
NEEDS = HERE / "requirements.txt"
VENV = HERE / f".venv-{sys.platform}"  # Windows and WSL can share this folder, but not what is installed.
WSL = "microsoft" in platform.release().lower()

SERVICE = "af0f6710-90d1-4777-b219-2f6ac9ec0921"
CONTROL = "86dbd266-d491-483f-9528-80163081ee17"
LIVE = "e7cb02a3-b05c-4bb5-9b0b-ac8c52c2061c"
DESCRIBE = 1
LARGEST = 65536  # bytes of description
# How each number is packed, and the one that means no reading.
TYPES = {"u8": ("B", 0xFF), "i8": ("b", -0x80), "u16": ("H", 0xFFFF), "i16": ("h", -0x8000), "u32": ("I", 0xFFFFFFFF), "i32": ("i", -0x80000000), "f32": ("f", None)}
WAIT = {"usb": 15, "bluetooth": 45}  # seconds for the first description

ORANGE = "dark_orange"
WIDEST = 112  # columns


# ---- What arrives


class Stop(Exception):
    """A problem that ends the program, in words for the person using it."""


def clean(text):
    """A device's text, without anything that could control the terminal."""
    return "".join(c for c in str(text) if c.isprintable())[:80]


def calculate(channel, x):
    """A calculated channel's value: straight lines between its points."""
    points = channel["points"]
    if x is None:
        return None
    if not points[0][0] <= x <= points[-1][0]:
        if channel.get("outside") != "clamp":
            return None
        return points[0][1] if x < points[0][0] else points[-1][1]
    for (x0, y0), (x1, y1) in zip(points, points[1:]):
        if x <= x1:
            return y0 + (y1 - y0) * (x - x0) / (x1 - x0)


def unpack(description, frame):
    """A Bluetooth frame's samples: (stream id, sequence, time, readings). None if the description doesn't cover it."""
    if len(frame) < 8:
        return None
    number, layout, sequence, ms = struct.unpack_from("<BBHI", frame)
    stream = next((s for s in description["streams"] if s["id"] == number), None)
    if not stream or layout != description.get("layout") or any(c.get("type") not in TYPES for c in stream["channels"]):
        return None
    packing = struct.Struct("<" + "".join(TYPES[c["type"]][0] for c in stream["channels"]))
    count, rest = divmod(len(frame) - 8, packing.size)
    if not count or rest or (count > 1 and "everyMs" not in stream):
        return None
    samples = []
    for i in range(count):
        readings = []
        for c, raw in zip(stream["channels"], packing.unpack_from(frame, 8 + i * packing.size)):
            missing = raw == TYPES[c["type"]][1] or not math.isfinite(raw)
            readings.append(None if missing else float(f"{raw * c.get('scale', 1) + c.get('offset', 0):.10g}"))
        samples.append((number, (sequence + i) & 0xFFFF, ms + i * stream.get("everyMs", 0), readings))
    return samples


class Reading:
    def __init__(self, channel):
        self.channel = channel
        self.now = self.low = self.high = None
        self.recent = deque(maxlen=200)

    def add(self, value):
        self.now = value
        self.recent.append(value)
        if value is not None:
            self.low = value if self.low is None else min(self.low, value)
            self.high = value if self.high is None else max(self.high, value)


class Session:
    """Everything received so far, and the file it goes to."""

    def __init__(self, path):
        self.path = path
        self.file = None
        self.status = ""
        self.description = None
        self.started = None
        self.readings = {}
        self.last = {}  # each stream's last (sequence, time)
        self.samples = self.lost = self.damaged = 0
        self.faults = []

    def write(self, line):
        if self.path:
            if not self.file:
                self.file = open(self.path, "wb")
            self.file.write(line + b"\n")

    def describe(self, description):
        """False if it's a version or a feature this program can't read."""
        if not str(description["oet"]).startswith("0.3") or description.get("requires"):
            raise Stop(f"The logger sends version {clean(description['oet'])} of the format, or a feature that this program can't read.")
        if not self.description or description["run"] != self.description["run"]:
            self.last = {}
        self.description = description
        channels = [c for s in description["streams"] for c in s["channels"]] + description.get("calculated", [])
        self.readings = {c["id"]: self.readings.get(c["id"]) or Reading(c) for c in channels}
        self.started = self.started or time.monotonic()

    def sample(self, number, ms, values, sequence=None):
        """False when it doesn't fit the description, or came before."""
        stream = next((s for s in self.description["streams"] if s["id"] == number), None)
        if not stream or len(values) != len(stream["channels"]):
            return False
        before = self.last.get(number)
        if before:
            if ms <= before[1]:
                return False
            if sequence is not None:
                self.lost += (sequence - before[0] - 1) & 0xFFFF if before[0] is not None else 0
            elif stream.get("everyMs"):
                self.lost += max(0, round((ms - before[1]) / stream["everyMs"]) - 1)
        self.last[number] = (sequence, ms)
        self.samples += 1
        for c, value in zip(stream["channels"], values):
            self.readings[c["id"]].add(value)
            for calculated in self.description.get("calculated", []):
                if calculated["from"] == c["id"]:
                    self.readings[calculated["id"]].add(calculate(calculated, value))
        return True

    def line(self, raw):
        """One line of the text a logger sends over USB."""
        raw = raw.rstrip(b"\r")
        text = raw
        if raw[-3:-2] == b"*":
            total = 0
            for byte in raw[:-3]:
                total ^= byte
            text = raw[:-3] if raw[-2:].upper() == b"%02X" % total else b""
        try:
            item = json.loads(text)
            if isinstance(item, dict) and "oet" in item:
                self.describe(item)
            elif not self.description:
                return  # What the chip prints as it starts, or half a line, isn't part of the log.
            elif isinstance(item, list):
                if not self.sample(item[0], item[1], item[2:]):
                    raise ValueError
            elif item.get("event", {}).get("type") == "fault":
                self.faults.append(clean(item["event"].get("text", "fault")))
        except (ValueError, KeyError, IndexError, TypeError, AttributeError):
            if self.description and raw and not raw.startswith(b"#"):
                self.damaged += 1
                self.write(raw)
            return
        self.write(raw)


# ---- Where it comes from


def find_port(console):
    from rich.prompt import IntPrompt
    from serial.tools import list_ports

    ports = [p for p in list_ports.comports() if p.vid is not None]
    if not ports:
        if WSL:
            hand_to_windows()
        sys.exit("No board found. Plug it in with a cable that carries data, not only power. Some boards also need their USB chip's driver, CP210x or CH340.")
    if len(ports) == 1:
        return ports[0].device
    if not sys.stdin.isatty():
        sys.exit(f"Several boards found. Name one: {', '.join(p.device for p in ports)}")
    for i, p in enumerate(ports, 1):
        console.print(f"  [{ORANGE}]{i}[/]  {p.device}  [dim]{clean(p.description)}[/]")
    return ports[IntPrompt.ask("Which one", choices=[str(i) for i in range(1, len(ports) + 1)], console=console) - 1].device


def usb(session, port, done):
    import serial

    try:
        with serial.serial_for_url(port, 115200, timeout=0.2) as device:
            session.status = port
            asked, rest = 0.0, b""
            while not done():
                if not session.description and time.monotonic() - asked > 1:
                    device.write(b"?")  # asks for the description
                    asked = time.monotonic()
                *lines, rest = (rest + device.read(device.in_waiting or 1)).split(b"\n")
                for line in lines:
                    session.line(line)
    except (serial.SerialException, OSError) as e:
        if session.samples:
            session.faults.append("The board was unplugged, or another program took the port")
            return
        if sys.platform == "linux" and "Permission denied" in str(e):
            raise Stop(f"You may not use {port} yet. Run this, then sign out and in again: sudo usermod -aG dialout $USER")
        raise Stop(f"Can't open {port}. Check its name, and that no other program has it open, such as a serial monitor.\n{e}")


async def bluetooth(session, done):
    from bleak import BleakClient, BleakScanner
    from bleak.exc import BleakError

    async def one_connection(device):
        gone = asyncio.Event()
        body, asked = bytearray(), 0.0
        described = False

        def on_control(_, chunk):
            nonlocal described
            if len(chunk) <= 9 or chunk[0] != DESCRIBE:
                return
            at, total = struct.unpack_from("<II", chunk, 1)
            if at != len(body) or total > LARGEST:
                return
            body.extend(chunk[9:])
            if len(body) < total:
                return
            try:
                description = json.loads(body)
                session.describe(description)
            except (ValueError, KeyError, TypeError):
                return  # Damaged on the way. It's asked for again.
            finally:
                body.clear()
            described = True
            # How numbers were packed has no use in a log.
            plain = {k: v for k, v in description.items() if k != "layout"}
            plain["streams"] = [{**s, "channels": [{k: v for k, v in c.items() if k not in ("type", "scale", "offset")} for c in s["channels"]]} for s in description["streams"]]
            session.write(json.dumps(plain, separators=(",", ":"), ensure_ascii=False).encode())

        def on_live(_, frame):
            nonlocal described
            if not described:
                return
            samples = unpack(session.description, bytes(frame))
            if samples is None:
                # A new layout means a new description. Anything else is a stream this program can't unpack.
                described = len(frame) < 2 or frame[1] == session.description.get("layout")
                return
            for number, sequence, ms, values in samples:
                if session.sample(number, ms, values, sequence):
                    session.write(json.dumps([number, ms, *values], separators=(",", ":")).encode())

        async with BleakClient(device, disconnected_callback=lambda _: gone.set()) as client:
            session.status = f"Bluetooth, {clean(device.name or device.address)}"
            await client.start_notify(CONTROL, on_control)
            await client.start_notify(LIVE, on_live)
            while not done() and not gone.is_set():
                if not described and time.monotonic() - asked > 2:
                    asked = time.monotonic()
                    await client.write_gatt_char(CONTROL, struct.pack("<BII", DESCRIBE, 0, len(body)), response=True)
                await asyncio.sleep(0.05)

    while not done():
        session.status = "Looking for a logger over Bluetooth…"
        # Losses are counted within a connection: what was sent while there was none isn't one.
        session.last = {number: (None, ms) for number, (_, ms) in session.last.items()}
        try:
            device = await BleakScanner.find_device_by_filter(lambda _, sent: SERVICE in [u.lower() for u in sent.service_uuids], timeout=5, service_uuids=[SERVICE])
        except (BleakError, OSError) as e:
            raise Stop(f"Can't use Bluetooth. Check that this computer has it and that it's on.\n{e.args[0] if e.args else e}")
        if device:
            try:
                await one_connection(device)
            except (BleakError, OSError, asyncio.TimeoutError):
                await asyncio.sleep(0.5)  # The link dropped. Look again.


# ---- What you see


def number(value, reading):
    if value is None:
        return "–"
    widest = max(abs(reading.low), abs(reading.high))
    return f"{value:.{0 if widest >= 100 else 2 if widest >= 1.5 else 3}f}"


def gauge(reading, width):
    low, high = reading.channel.get("min"), reading.channel.get("max")
    if low is None or high is None or high <= low:
        return "", ""  # The logger doesn't say what its range is.
    if reading.now is None:
        return "", "─" * width
    full = round(width * min(1, max(0, (reading.now - low) / (high - low))))
    return "━" * full, "─" * (width - full)


def graph(reading, width):
    values = list(reading.recent)
    values = [values[i] for i in range(len(values) - 1, -1, -max(1, reading.recent.maxlen // width))][::-1]
    span = (reading.high or 0) - (reading.low or 0)
    return "".join(" " if v is None else "▁▂▃▄▅▆▇█"[round(7 * (v - reading.low) / span) if span else 3] for v in values[-width:]).rjust(width)


def view(session, console):
    from rich import box
    from rich.panel import Panel
    from rich.table import Table
    from rich.text import Text

    # Every width but the names' is fixed, and the names don't change, so nothing moves as the numbers do.
    width = min(console.width, WIDEST)
    wide = width >= 106
    readings = list(session.readings.values())
    table = Table(box=None, expand=True, header_style="dim", padding=(0, 1))
    table.add_column("Reading", no_wrap=True, overflow="ellipsis", ratio=1)
    table.add_column("Now", justify="right", no_wrap=True, width=8)
    table.add_column("", no_wrap=True, width=min(12, max([len(clean(r.channel["unit"])) for r in readings], default=0)))
    table.add_column("", no_wrap=True, width=16 if wide else 10)
    if wide:
        table.add_column("Lowest to highest", justify="right", no_wrap=True, width=20)
        table.add_column("Lately", no_wrap=True, width=24)
    for reading in readings:
        c = reading.channel
        full, empty = gauge(reading, 16 if wide else 10)
        spread = "" if reading.low is None else f"{number(reading.low, reading)} to {number(reading.high, reading)}"
        row = [Text(clean(c.get("name") or c["id"])), Text(number(reading.now, reading), style="bold"), Text(clean(c["unit"]), style="dim"), Text.assemble((full, ORANGE), (empty, "bright_black"))]
        table.add_row(*row, *([Text(spread, style="dim"), Text(graph(reading, 24), style=ORANGE)] if wide else []))
    if not session.description:
        body = Text(session.status or "Waiting for the logger…")
        return Panel(body, title="Open Engine Telemetry", title_align="left", border_style=ORANGE, box=box.ROUNDED, width=width)
    device = session.description.get("device", {})
    title = Text(" ".join(clean(device[k]) for k in ("make", "model", "firmware") if k in device) or "Logger", style="bold")
    if session.description.get("simulated"):
        title.append("  made-up readings", style="yellow")
    foot = Text(f"{session.status}   {time.monotonic() - session.started:.0f} s   {session.samples:,} samples   ", style="dim")
    foot.append(f"{session.lost:,} lost", style="yellow" if session.lost else "dim")
    if session.path:
        foot.append(f"   saving {Path(session.path).name}", style="dim")
    return Panel(table, title=title, subtitle=foot, title_align="left", subtitle_align="left", border_style=ORANGE, box=box.ROUNDED, width=width)


def result(session, console):
    """What came of it, in a few lines. Gives back the exit code."""
    from rich.text import Text

    def say(good, text):
        console.print(Text.assemble(("✓ ", "bold green") if good else ("! ", "bold yellow"), text), soft_wrap=True)

    if not session.samples:
        console.print(Text.assemble(("✗ ", "bold red"), "No readings came."), soft_wrap=True)
        return 1
    say(not session.lost, f"{session.samples:,} samples, {f'{session.lost:,} lost' if session.lost else 'none lost'}")
    if session.damaged:
        say(False, f"{session.damaged:,} lines couldn't be read")
    for text in dict.fromkeys(session.faults):
        say(False, text)
    if session.file:
        say(True, f"Saved {session.path}")
        console.print("  To check it: https://openenginetelemetry.org/check/", style="dim", highlight=False, soft_wrap=True)
    return 1 if session.damaged else 0


# ---- Starting


def hand_to_windows():
    """WSL has no Bluetooth or USB of its own, but it can start Windows programs. Doesn't come back."""
    python = shutil.which("py.exe") or shutil.which("python.exe")
    if not python:
        sys.exit("WSL can't reach USB or Bluetooth itself. Install Python on Windows from python.org, then run this again, here or in PowerShell.")
    print("WSL can't reach USB or Bluetooth itself, so this runs with Windows' Python.", flush=True)
    script = subprocess.run(["wslpath", "-w", str(Path(__file__).resolve())], check=True, capture_output=True, text=True).stdout.strip()
    sys.exit(run([python, script, *sys.argv[1:]]))


def run(command):
    """Runs it to its end. Ctrl+C is the other program's to answer."""
    child = subprocess.Popen(command)
    while True:
        try:
            return child.wait()
        except KeyboardInterrupt:
            pass


def set_up():
    """The packages go in a folder of their own, so nothing else on the computer changes. Gives back its Python."""
    python = VENV / ("Scripts/python.exe" if os.name == "nt" else "bin/python")
    done = VENV / "installed.txt"
    if done.exists() and done.read_text() == NEEDS.read_text():
        return python
    print("First run: getting what this needs. It takes about a minute.", flush=True)
    try:
        subprocess.run([sys.executable, "-m", "venv", "--clear", str(VENV)], check=True)
        subprocess.run([str(python), "-m", "pip", "install", "--quiet", "--disable-pip-version-check", "-r", str(NEEDS)], check=True)
    except subprocess.CalledProcessError:
        sys.exit("That didn't work. " + ("On Ubuntu and Debian, run this first: sudo apt install python3-venv" if sys.platform == "linux" else "Check the internet connection, then run it again."))
    done.write_text(NEEDS.read_text())
    return python


def main():
    parser = argparse.ArgumentParser(description="Watch what the logger sends, live, and save it as a log. Ctrl+C stops it.")
    parser.add_argument("link", nargs="?", choices=["usb", "bluetooth"], help="how to connect. Left out, it asks")
    parser.add_argument("port", nargs="?", help="the USB port, such as COM3 or /dev/ttyUSB0. Left out, it looks for the board")
    parser.add_argument("--seconds", type=float, help="stop after this long. Left out, it runs until Ctrl+C")
    parser.add_argument("--save", metavar="FILE", help="save what arrives as a log, such as drive.oet. Replaces the file")
    options = parser.parse_args()
    if sys.version_info < (3, 9):
        sys.exit("This needs Python 3.9 or later.")
    if WSL and (options.link == "bluetooth" or (options.port or "").upper().startswith("COM")):
        hand_to_windows()

    if Path(sys.prefix).resolve() != VENV.resolve():
        code = run([str(set_up()), str(Path(__file__).resolve()), *sys.argv[1:]])
        if sys.platform == "darwin" and code == -6:
            print("\033[?25h" if sys.stdout.isatty() else "", end="", flush=True)  # The live view had hidden the cursor.
            sys.exit("macOS stopped this, because the app it runs in may not use Bluetooth. Run it in Terminal, and allow Bluetooth when asked, or in System Settings > Privacy & Security > Bluetooth.")
        sys.exit(code)

    for stream in (sys.stdout, sys.stderr):
        stream.reconfigure(encoding="utf-8")
    from rich.console import Console
    from rich.live import Live
    from rich.prompt import Prompt

    console = Console()
    if not options.link:
        if not sys.stdin.isatty():
            parser.error("say usb or bluetooth")
        options.link = Prompt.ask("Connect over", choices=["usb", "bluetooth"], default="usb", console=console)
        if WSL and options.link == "bluetooth":
            sys.argv.append("bluetooth")
            hand_to_windows()
    port = options.port or find_port(console) if options.link == "usb" else None
    session = Session(options.save)
    began = time.monotonic()

    def done():
        if session.started:
            return options.seconds is not None and time.monotonic() - session.started >= options.seconds
        return time.monotonic() - began > WAIT[options.link]

    live = Live(get_renderable=lambda: view(session, console), console=console, refresh_per_second=8, transient=True)
    try:
        with live if console.is_terminal else contextlib.nullcontext():
            if options.link == "usb":
                usb(session, port, done)
            else:
                asyncio.run(bluetooth(session, done))
    except KeyboardInterrupt:
        pass
    except Stop as e:
        sys.exit(str(e))
    finally:
        if session.file:
            session.file.close()
    if session.description:
        console.print(view(session, console))
    else:
        sys.exit("Nothing came. Check that the logger is running" + (", and that it's the right port." if port else ", near, and not connected to another app or phone."))
    sys.exit(result(session, console))


if __name__ == "__main__":
    main()
