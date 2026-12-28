/**
 * @file  modbus.c
 * Modbus RTU frame handling. The register map is in modbus.h.
 */
#include "modbus.h"

/* CRC-16/Modbus (reflected polynomial 0xA001, initial value 0xFFFF). */
uint16_t modbus_crc(const uint8_t *p, size_t n)
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c & 1) ? (c >> 1) ^ 0xA001 : c >> 1;
    }
    return c;
}

/* Append the CRC, low byte first. @return total frame length. */
static size_t finish(uint8_t *tx, size_t n)
{
    uint16_t c = modbus_crc(tx, n);
    tx[n] = c & 0xFF; tx[n + 1] = c >> 8;
    return n + 2;
}

/**
 * Build an exception reply.
 * @param code 1 = bad function, 2 = bad address, 3 = bad value or refused
 */
static size_t fail(uint8_t *tx, uint8_t fn, uint8_t code)
{
    tx[0] = MODBUS_ADDR; tx[1] = fn | 0x80; tx[2] = code;
    return finish(tx, 3);
}

/* @return value of holding register r, 0 if unused or channel disabled. */
static uint16_t reg_read(const app_t *a, uint16_t r)
{
    if (r == 0) return (uint16_t)a->mode;
    int ch = (r >= 20) ? 1 : 0;
    int off = r - (ch ? 20 : 10);
    if (off < 0 || off > 2 || !app_channel_enabled(a, ch)) return 0;
    const scale_t *s = &a->scale[ch];
    int32_t net = scale_net_g(s);
    if (off == 0) return 1u | (scale_stable(s) << 1) | (scale_overload(s) << 2);
    return off == 1 ? (uint16_t)((uint32_t)net >> 16) : (uint16_t)net;
}

/* @return false if the register or value is refused. */
static bool reg_write(app_t *a, uint16_t r, uint16_t v)
{
    if (r == 0) return app_set_mode(a, v);
    if (r == 1) {
        int ch = v >= 10, cmd = v % 10;
        if (v > 13 || !app_channel_enabled(a, ch)) return false;
        if (cmd == 1) return scale_zero(&a->scale[ch]);
        if (cmd == 2) return scale_tare(&a->scale[ch]);
        if (cmd == 3) return scale_rezero(&a->scale[ch]);
        return false;
    }
    if (r == 2 || r == 3)
        return app_channel_enabled(a, r - 2) && scale_calibrate(&a->scale[r - 2], v);
    return false;
}

/**
 * Process one complete request frame.
 * @param rx request, n its length (only 8-byte requests are supported)
 * @param tx reply buffer, at least 64 bytes
 * @return reply length, 0 = send nothing (other address or bad CRC)
 */
size_t modbus_handle(app_t *a, const uint8_t *rx, size_t n, uint8_t *tx)
{
    if (n != 8 || rx[0] != MODBUS_ADDR) return 0;
    if (modbus_crc(rx, 6) != (uint16_t)(rx[6] | rx[7] << 8)) return 0;
    uint16_t reg = rx[2] << 8 | rx[3], val = rx[4] << 8 | rx[5];
    if (rx[1] == 3) {
        if (val < 1 || val > 24 || reg + val > 24) return fail(tx, 3, 2);
        tx[0] = MODBUS_ADDR; tx[1] = 3; tx[2] = val * 2;
        for (uint16_t i = 0; i < val; i++) {
            uint16_t v = reg_read(a, reg + i);
            tx[3 + 2 * i] = v >> 8; tx[4 + 2 * i] = v & 0xFF;
        }
        return finish(tx, 3 + 2 * val);
    }
    if (rx[1] == 6) {
        if (!reg_write(a, reg, val)) return fail(tx, 6, 3);
        for (int i = 0; i < 8; i++) tx[i] = rx[i];
        return 8;
    }
    return fail(tx, rx[1], 1);
}
