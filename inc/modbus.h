/**
 * @file  modbus.h
 * Modbus RTU slave: function 03 (read) and 06 (write single register).
 * Not yet connected to a serial port on the target.
 */
#ifndef MODBUS_H
#define MODBUS_H
#include <stddef.h>
#include "app.h"

/* Holding registers (function 03 read, 06 write)
   0 mode (1=CH1, 2=CH2, 3=both)
   1 command: 1=calibration zero, 2=tare, 3=scale zero   (+0 for CH1, +10 for CH2)
   2 calibrate CH1 with this many grams    3 same for CH2
   10..13 CH1: status, net high, net low, reserved
   20..23 CH2: same
   status bits: 0 enabled, 1 stable, 2 overload */
uint16_t modbus_crc(const uint8_t *p, size_t n);
size_t   modbus_handle(app_t *a, const uint8_t *rx, size_t n, uint8_t *tx); /* tx >= 64 */
#endif
