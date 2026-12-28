# What the board needs

This lists what a board for this firmware needs around the ESP32. It isn't a finished or tested circuit. Have someone who knows car electronics look over a design before it goes in a car.

## Pins

`src/board.h` has the same list. Change both together.

| Signal | ESP32 | ESP32-S3 | What goes between it and the pin |
| --- | --- | --- | --- |
| Tach | GPIO 27 | GPIO 4 | A circuit that turns the ignition's signal into clean 0 to 3.3 V pulses. See below |
| Wideband output, 0 to 5 V | GPIO 34 | GPIO 1 | 15k over 10k, so 5 V becomes 2 V |
| Battery, after protection | GPIO 35 | GPIO 2 | 100k over 15k, so 16 V becomes 2.1 V |
| SD card select, clock, MISO, MOSI | GPIO 5, 18, 19, 23 | GPIO 10, 12, 13, 11 | 3.3 V card socket, straight to the pins |
| Mark button | GPIO 0 | GPIO 0 | To ground. It is the BOOT button on most dev boards |

**Choosing other pins:**

- **Analog sensors need ADC1:** GPIO 32 to 39 on an ESP32, GPIO 1 to 10 on an ESP32-S3. The other converter, ADC2, stops working while Wi-Fi is on.
- **Keep the voltage at an ESP32's analog pin between 0.15 and 2.45 V.** Outside that it reads wrong. Above 3.3 V damages the chip.
- **Leave the boot pins alone:** GPIO 0, 2, 5, 12 and 15 on an ESP32, and GPIO 0, 3, 45 and 46 on an ESP32-S3. What is wired to one can stop the chip from starting. GPIO 5 is safe for the card because its select line rests high.
- **GPIO 34 to 39 on an ESP32 are inputs only,** with no pull-up inside.

## Things that destroy boards in cars

- **The supply isn't 12 V.** It dips below 6 V while cranking, sits near 14 V when running, and can spike far higher when a load or the battery is disconnected. Use a fuse, reverse-polarity protection, a transient suppressor made for cars, and a regulator rated for what gets past it.
- **An ignition coil's terminal reaches hundreds of volts.** Never connect it to a pin through resistors alone. Use a tach output made for a gauge if there is one, and an optocoupler or a clamped and filtered input either way.
- **Every wire that leaves the board picks up noise and spikes.** Give each input a series resistor, a clamp and a small capacitor.
- **Ground the wideband's output at the gauge's own ground.** The heater's current through a shared wire shifts the reading.

## Power

If the board can keep the ESP32 running for a moment after the ignition goes off, the last lines reach the card. If not, a power cut loses two seconds at most, and the rest of the file still reads.
