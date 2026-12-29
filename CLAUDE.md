# Two-channel weighing board (firmware)

## Hardware (from seller brochure, not yet verified on a board)
STM32F103C8T6, ADS1232 (24-bit, 2 channels), REF5025, RS-485, 12/24 V, SWD header.
No schematic. Pins in port/port_stm32.c are PLACEHOLDERS: never treat them as real.

## Layout
inc/config.h  channel, capacity, division, filter
src/          portable logic, no HAL includes (runs on PC)
port/         STM32 HAL glue only
tests/        PC tests with a simulated ADC

## Rules
- Run `make test` after every change to src/ or inc/.
- C11, no dynamic memory. 64 KB flash, 20 KB RAM.
- One load cell at a time (ch 1|2). There is no two-channel mode.
- Do not change chip option bytes or read protection without asking.

## Still missing
Real pin map, periodic ADC offset calibration, SPEED/GAIN pin setup.

## Build
`cmake --preset Debug && cmake --build --preset Debug`
core/ = startup, linker script, clock, main. Drivers/ = ST vendor code, do not edit.
Define PINS_CONFIRMED only after the pin map is verified on the real board.
No CubeMX .ioc file: the project was assembled by hand from ST's repositories.

## Console
src/cli.c: text commands on USART1 (PA9/PA10, 115200, unverified).
tools/sim.c: same commands on the PC (`make sim`).
SPEED/GAIN1/GAIN0 are assumed wired to the MCU (PB12-14 are placeholders).

## Protocol
No Modbus. Text commands (src/cli.c) over RS-485 via a UART, half duplex.
DE pin PA8 is a placeholder.

## Storage
src/storage.c: record with CRC in two alternating 1 KB pages at 0x0800F800.
Bump VERSION when the record changes. Never write flash in the main loop.

## Zero behavior
After restoring calibration, the selected channel waits for a stable, unsaturated
reading and attempts initial zero once, from -5% to +15% of capacity relative to
calibration zero. Outside that range, it retains calibration zero and reports
INITIAL ZERO OUT OF RANGE. Loads inside the range can be zeroed: start with an
empty platform. Initial zero and tracking offsets are not saved.
The stable, calibrated center-of-zero indication uses unrounded gross weight
within +/-0.25 division. Untared, stable zero tracking operates within
0.5 division at up to 0.5 division/second, bounded to +/-2% of capacity
relative to calibration zero. It does not track when the initial offset is
already outside that bound.
These settings are provisional and do not establish legal-for-trade compliance.

## Safety
ADC timeout and stuck-DOUT detection in src/app.c. IWDG (about 2 s) is
refreshed only in the main loop: do not refresh it from an interrupt.
