# Two-channel weighing firmware

Experimental STM32 firmware for a weighing board with an ADS1232 ADC. It reads
one selected load-cell channel at a time and provides a text console on a
TTL serial port. Portable weighing logic also runs in a PC simulator.

**Hardware has not been verified.** The pin map in
[port/port_stm32.c](port/port_stm32.c) comes from the schematic
`two_weight_sch_V2` (title block V1.0). Check it against the board before
enabling `PINS_CONFIRMED`.

| Signal | Pin |
| --- | --- |
| ADS1232 DOUT, SCLK, PDWN, SPEED | PA4, PA5, PA6, PA7 |
| ADS1232 GAIN1, GAIN0, A0 (low = CH1) | PB0, PB1, PB2 |
| Console TX, RX (header H5, 3.3 V TTL) | PB10, PB11 |

This project is not certified for legal-for-trade use. Calibration, accuracy,
timing and safety require verification on the actual hardware.

## Project layout

- [inc/config.h](inc/config.h): build-time weighing and filter defaults.
- [src/](src/): portable ADC, weighing, application, console and storage logic.
- [port/](port/): STM32 HAL hardware interface.
- [core/](core/): startup, linker script, clock and firmware entry point.
- [tests/](tests/): PC tests with simulated ADC and flash.
- [tools/sim.c](tools/sim.c): interactive PC simulator.
- [Drivers/](Drivers/): ST HAL and CMSIS vendor code.

## PC tests and simulator

Install a C11-capable GCC and Make, then run the POSIX simulator and tests
on Linux, WSL or another POSIX system:

```sh
make test
make sim
```

In the simulator, `help` lists console commands. Simulator-only commands
include `load <grams>` (or just `<grams>`), `reboot`, `stream rate <ms>`, `noise <grams>`,
`noise off`, `noise default`, `adc off`, `adc low`, `adc on`, and `exit`.
Settings and calibration persist in `sim_flash.bin` in the current directory.

`reboot` restarts the simulated firmware, reloads saved settings and repeats
initial zero. The simulated load, noise setting and ADC fault state stay as
they were; unsaved firmware settings and tare are lost.

`stream rate <ms>` sets the simulator's `b`, `w` and `both` report interval to
50-500 ms. It defaults to 250 ms and resets on `reboot`. It does not change
the ADC rate or per-conversion `stream raw`. Firmware streaming remains at
250 ms.

`noise <grams>` sets the simulated random noise amplitude to +/- that many
grams (0 to capacity); `noise off` disables it. `noise default` restores the
original +/-100 ADC counts, which is also the startup default. Noise settings
are not saved. Filtering reduces the noise seen by the stability check, so a
larger amplitude or `filter 1 1` can help test unstable readings.

Example calibration:

```text
load 0
zero
load 2000
cal 2000
w
```

On hardware, use a known test mass and wait for a stable, unsaturated reading
before each calibration step. `zero` stages the empty-platform reading without
changing the current calibration. While calibration is pending, `w` reports
`calibration pending` and `z`/`t` operations are refused. `cal` saves and
activates the new calibration only after both steps succeed. If saving fails,
the previous calibration remains active in memory and the staged zero can be
retried. Use `cal cancel` to abandon the staged zero, or restart to reload the
newest valid flash record. Without storage, `cal` reports that it was not saved.
An ADC fault or rate change invalidates a staged zero; repeat `zero` before
`cal`. On a conversion timeout or stuck-low data line, the firmware attempts
an ADC reset and offset calibration. Repeated resets are spaced by the ADC
timeout; reset timing and recovery still require hardware verification.

Weight output reports `adc saturated` without a numeric weight when the latest
raw sample reaches either ADC limit. Raw-count commands remain available.
Gross weight above capacity plus nine divisions is reported as overload; there
is no separate underload indication yet.

## STM32 build

The firmware build requires CMake 3.22 or later, Ninja, and an
`arm-none-eabi-gcc` toolchain with the libraries referenced by
[arm-gcc.cmake](arm-gcc.cmake) and [CMakeLists.txt](CMakeLists.txt).

```sh
cmake --preset Debug
cmake --build --preset Debug
```

The output is `build/weigh.elf`. By default, `PINS_CONFIRMED` is **off**:
the firmware configures the clock but does not initialize or drive board pins.
Only after verifying the complete pin map on the real board should an enabled
build be configured:

```sh
cmake --preset Debug -DPINS_CONFIRMED=ON
cmake --build --preset Debug
```

There is no CubeMX `.ioc` file. Do not change chip option bytes or read
protection without an explicit decision.

## Console

The console is USART3 on header H5, 115200 baud, 8N1, 3.3 V TTL. The on-board
RS-485 transceiver is not used. The protocol is plain text, not Modbus.

| Command | Action |
| --- | --- |
| `id` | Identify the firmware family and text protocol version (read-only). |
| `b`, `w` | Show raw/filtered counts or net weight and status. |
| `zero`, `cal <grams>`, `cal cancel` | Stage calibration zero, calibrate with a known mass, or cancel. |
| `z` | Set operating zero within the configured range. |
| `t`, `t <grams>` | Toggle weighed tare or set preset tare; `t 0` clears preset tare. |
| `ch 1`, `ch 2` | Select the input channel. |
| `lock`, `unlock` | Save a lock on the selected channel, or unlock it. |
| `gain 1\|2\|64\|128` | Set ADC gain; changing gain clears calibration. |
| `rate 10\|80` | Set ADC samples per second. |
| `interval single\|dual` | Save single-interval or dual-interval mode. Changing modes clears tare. |
| `stream b\|w\|both` | Report counts, weight, or both every 250 ms. |
| `stream raw` | Send numbered counts read by the firmware; a gap indicates dropped queued samples. |
| `stream off` | Stop continuous reporting. |
| `filter 0..4`, `filter <taps> <stages>` | Select a preset or custom moving-average filter. |
| `info`, `help` | Show settings or command help. |
| `save` | Save settings and calibration. |
| `defaults yes` | Restore defaults, clear calibration, and save if storage is available. |
| `x`, `n` | Inspect stored records or their hexadecimal contents. |

For desktop identification, send `id` followed by a line ending. The exact
response is `id weigh_test protocol=1\r\n`, on both hardware and the simulator.
This identifies the firmware family and protocol version, not a unique board,
firmware build, or hardware-versus-simulator mode. Arguments are rejected with
`err, type: id\r\n`. The command does not change settings, channel, tare, zero,
or streaming, and remains available during ADC/storage faults and channel lock.
Identification is not authentication; opening or probing an unrelated serial
device can still disturb it. Use a user-approved port or discovery allowlist.

Desktop clients must read lines continuously: stream reports and command replies
share the connection, and `id` does not stop streaming. Only one stream mode is
active at a time. Multiline replies such as `help`, `x` and `n` have no explicit
end marker; do not treat a quiet timeout or a stopped stream as proof that a
reply is complete. Keep diagnostic output visible and serialize commands.

The defaults are 15 kg capacity, 5 g division, gain 128, 80 samples/s and a
four-stage, three-tap filter. Adjust [inc/config.h](inc/config.h) and rebuild
as needed. Channel selection remains available until `lock` saves the current
channel. While locked, selecting the other channel and restoring defaults are
refused; `unlock` must be saved first. The saved channel is selected while the
ADC is powered down, before it starts converting. `info` shows the lock state
and the newest valid saved record's format version (`ver=none` if there is none).
If a nonempty saved record is invalid, the channel is locked and weighing is
disabled. After inspecting the storage error, `unlock yes` explicitly accepts
the newest valid record; if neither record is valid, it resets the stored
settings and calibration. Existing version-2 calibration records are restored
unlocked. Version-2, version-3 and version-4 calibrations are converted from
counts per gram to signed span (grams per count), and saved as version 5 on the
next save. The `x` command shows each stored span in grams per count.
Calibrations outside the range possible with the current capacity, the
minimum 1,000-count calibration change and the 24-bit ADC are rejected.
Older firmware cannot read version 5; keep a backup before downgrading.
The default single-interval mode uses 5 g divisions. Dual-interval mode uses
2 g up to 6 kg gross and 5 g above 6 kg gross, including for net indications.
The 6 kg transition is resolved to the nearest ADC count. Net is computed from
the indicated gross minus tare and rounded to the
gross-selected division, so displayed net may not equal that subtraction
exactly. Changing interval modes clears tare on both channels and requires
repeating any staged calibration zero. Version-2 and version-3 records load in
single-interval mode and upgrade on the next save.
The dual-interval behavior is experimental and has not been assessed for
legal-for-trade compliance.
Streaming stops on reset. UART output uses a 512-byte interrupt-driven circular
buffer. If it fills, output is held until space is available and a warning is
sent; commands may be delayed. A stalled transmitter stops streaming and
reports a timeout if transmission recovers. Flash operations can still delay
sampling, and raw-stream numbers cannot reveal ADC conversions missed before
the firmware reads them.

Commands are limited to 31 printable characters. An overlong line is discarded
with `err, command too long`. On receive-buffer overflow or UART overrun, the
firmware discards buffered input and waits for a clean line ending before
reporting `err, uart receive overrun`. If no error appears, send Enter; retry
the command after the error.
Buffered commands around the overrun may also need to be retried.

## Zero and storage behavior

After saved calibration is restored, each calibrated channel is zeroed once,
the first time it is read, from **-5% to +15% of capacity** relative to
calibration zero (-750 g to +2,250 g). A real load within this range is zeroed:
**start with an empty platform**. Outside the range `w` reports
`zero error, unload the platform`, weighed tare is refused, and zeroing is
retried until the reading is in range.

`center zero` indicates a stable reading within 0.25 division of zero. Automatic
zero tracking operates when stable and untared, within 0.5 division of zero, at
up to 0.5 division per second. Tracking and `z` are limited to +/-2% of capacity
around the initial zero, or around calibration zero if there was none.

Calibration and settings use two alternating flash pages with CRC checks.
Operating zero, tracking offsets and tare are not saved. ADC timeout and
stuck-data detection and an independent watchdog are implemented, but their
behavior and timing still need hardware testing.

Clock, UART and watchdog initialization failures stop normal operation. If GPIO
was initialized, the ADC is powered down; interrupts are disabled. An already
running watchdog can still reset the board. Earlier watchdog startup and fault
indication still need assessment and hardware testing.
