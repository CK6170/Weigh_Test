# Two-channel weighing firmware

Experimental STM32 firmware for a weighing board with an ADS1232 ADC. It reads
one selected load-cell channel at a time and provides a text console over
RS-485. Portable weighing logic also runs in a PC simulator.

**Hardware has not been verified.** The STM32F103C8T6, ADS1232, REF5025,
RS-485 interface, power supply and SWD header are based on a seller brochure,
not a schematic or board measurements. The pin assignments in
[port/port_stm32.c](port/port_stm32.c) are placeholders, including the ADC
control, UART and RS-485 direction pins. Do not treat them as a wiring guide.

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
include `load <grams>`, `adc off`, `adc low`, `adc on`, and `exit`.
Settings and calibration persist in `sim_flash.bin` in the current directory.

Example calibration:

```text
load 0
zero
load 2000
cal 2000
w
```

On hardware, use a known test mass and wait for a stable reading before each
calibration step. `cal` saves calibration automatically when storage is
available; check the response for `save failed`.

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

The assumed console is USART1, 115200 baud, 8N1, through a half-duplex RS-485
transceiver. Its pins and transceiver control are unverified. The protocol is
plain text, not Modbus.

| Command | Action |
| --- | --- |
| `b`, `w` | Show raw/filtered counts or net weight and status. |
| `zero`, `cal <grams>` | Set calibration zero, then calibrate with a known mass. |
| `z` | Set operating zero within the configured range. |
| `t`, `t <grams>` | Toggle weighed tare or set preset tare; `t 0` clears preset tare. |
| `ch 1`, `ch 2` | Select the input channel. |
| `gain 1\|2\|64\|128` | Set ADC gain; changing gain clears calibration. |
| `rate 10\|80` | Set ADC samples per second. |
| `stream b\|w\|both` | Report counts, weight, or both every 250 ms. |
| `stream off` | Stop continuous reporting. |
| `filter 0..4`, `filter <taps> <stages>` | Select a preset or custom moving-average filter. |
| `info`, `help` | Show settings or command help. |
| `save` | Save settings and calibration. |
| `defaults yes` | Restore defaults, clear calibration, and save if storage is available. |
| `x`, `n` | Inspect stored records or their hexadecimal contents. |

The defaults are 15 kg capacity, 5 g division, gain 128, 80 samples/s and a
four-stage, three-tap filter. Adjust [inc/config.h](inc/config.h) and rebuild
as needed. Channel selection is available through the console; the firmware
does not enforce a fixed single-channel configuration.
Streaming sends unsolicited reports over the shared RS-485 bus; enable it only
when the other connected devices permit it. It stops on reset.

## Zero and storage behavior

After saved calibration is restored, the selected channel waits for a stable,
unsaturated reading and attempts initial zero once, from **-5% to +15% of
capacity** relative to calibration zero. At the default capacity, that is
-750 g to +2,250 g. A real load within this range can be zeroed: **start with
an empty platform**. Outside the range, calibration zero is retained and the
console reports `initial zero out of range`.

`center zero` indicates a stable, calibrated, unrounded gross reading within
0.25 division of zero. Automatic zero tracking operates when stable, calibrated
and untared, within 0.5 division of operating zero. It adjusts at up to
0.5 division per second and stays within the configured +/-2% operating-zero
range relative to calibration zero. Tracking does not operate while an initial
offset is already outside that range.

Calibration and settings use two alternating flash pages with CRC checks.
Operating zero, tracking offsets and tare are not saved. ADC timeout and
stuck-data detection and an independent watchdog are implemented, but their
behavior and timing still need hardware testing.
