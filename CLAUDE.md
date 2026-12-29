# Two-channel weighing board (firmware)

## Hardware (from schematic two_weight_sch_V2, not yet verified on a board)
STM32F103C8T6, ADS1232 (24-bit, 2 channels), REF5025, SP485 RS-485, SWD header.
ADC: DOUT PA4, SCLK PA5, PDWN PA6, SPEED PA7, GAIN1 PB0, GAIN0 PB1, A0 PB2.
Console: USART3 PB10/PB11 (header H5, TTL). RS-485 (USART1 PA9/PA10) is unused.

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
Verification on the board, periodic ADC offset calibration.

## Build
`cmake --preset Debug && cmake --build --preset Debug`
core/ = startup, linker script, clock, main. Drivers/ = ST vendor code, do not edit.
Define PINS_CONFIRMED only after the pin map is verified on the real board.
No CubeMX .ioc file: the project was assembled by hand from ST's repositories.

## Console
src/cli.c: text commands on USART3, 115200 8N1. No Modbus.
tools/sim.c: same commands on the PC (`make sim`).

## Storage
src/storage.c: record with CRC in two alternating 1 KB pages at 0x0800F800.
Bump VERSION when the record changes. Never write flash in the main loop.

## Zero behavior
Each calibrated channel gets an initial zero the first time it is read
(-5% to +15% of capacity from calibration zero); out of range shows an error and
is retried. "z" and zero tracking are limited to +/-2% around the initial zero.
Tracking: stable, untared, within 0.5 d, at up to 0.5 d/s.
Center of zero: +/-0.25 d. Provisional, not legal-for-trade verified.

## Safety
ADC timeout and stuck-DOUT detection in src/app.c. IWDG (about 2 s) is
refreshed only in the main loop: do not refresh it from an interrupt.
