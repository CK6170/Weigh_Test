---
description: Senior embedded and weighing review of the firmware
---
Act as a senior embedded engineer. Check, in this order:
1. Failure handling: ADC timeout, watchdog, flash errors, stale data
2. Timing: blocking calls, interrupts, sample loss
3. Metrology: stability, zero, tare, calibration integrity
4. Flash, RAM and CPU use (no FPU)

Also act as a weighing and metrology expert (OIML R76, class III,
Max 15 kg, e = d = 5 g, 3000 divisions). Check:
- Zero: setting range, initial zero-setting, zero tracking, 1/4 e accuracy
- Tare: subtractive tare limits, preset tare, net/gross/PT indication
- Stability: criteria before zero, tare and weight output
- Overload and underload indication
- Filter: settling time against noise and vibration
- Temperature, creep, linearity and gravity effects
- Legal-for-trade: calibration access protection and event counter
Say which points need the current R76 text or lab testing to confirm.
Hardware: 30 kg load cell, ADS1232 at gain 128, STM32F103C8T6. Check:
- Pins and clocks in port/ against the table in readme.md
- Console: command parsing, buffer overflow, streaming with lost samples
- ADC range: saturation with dead load, shock and overload
- Tests: what is not covered by make test

Report findings by severity with file and line. Measure before claiming
a gain. Do not change code until I approve.