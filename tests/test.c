/**
 * @file  test.c
 * PC tests against a simulated ADS1232. assert() stops at the first failure.
 */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "modbus.h"
#include "cli.h"

/* Simulated ADS1232 */
static int32_t level[2] = { 8000, -3000 };
static int sel, clk, pulses, reads[2], out;
static uint32_t word;
static int fresh, offset_cals, g1, g0, fast;
/* Fake SCLK: shifts out level[sel] and counts reads and offset calibrations. */
static void m_sclk(int v)
{
    if (v && !clk && pulses == 0 && !fresh) offset_cals++;   /* 26th clock */
    else if (v && !clk) {
        fresh = 0;
        if (pulses == 0) word = (uint32_t)level[sel] & 0xFFFFFF;
        out = pulses < 24 ? (word >> (23 - pulses)) & 1 : 1;
        if (++pulses == 25) { pulses = 0; reads[sel]++; out = 0; }
    }
    clk = v;
}
static void m_pdwn(int v) { (void)v; }
static void m_a0(int v) { sel = v; }
static int  m_dout(void) { if (!clk) { fresh = 1; return 0; } return out; }
static void m_gain(int a, int b) { g1 = a; g0 = b; }
static void m_speed(int f) { fast = f; }
static void m_delay(uint32_t u) { (void)u; }
static const ads1232_io_t io = { m_sclk, m_pdwn, m_a0, m_dout, m_delay, m_gain, m_speed };

/* Poll the application n times (one sample per call). */
static void run(app_t *a, int n) { while (n--) app_poll(a); }

/* Build a Modbus request with CRC and pass it to the handler. */
static size_t req(app_t *a, uint8_t fn, uint16_t r, uint16_t v, uint8_t *tx)
{
    uint8_t q[8] = { 1, fn, r >> 8, r & 0xFF, v >> 8, v & 0xFF };
    uint16_t c = modbus_crc(q, 6);
    q[6] = c & 0xFF; q[7] = c >> 8;
    return modbus_handle(a, q, 8, tx);
}

int main(void)
{
    app_t a; uint8_t tx[64];

    /* Single-channel modes: the other cell is never read. */
    for (int mode = LC_CH1_ONLY; mode <= LC_CH2_ONLY; mode++) {
        int ch = mode - 1;
        reads[0] = reads[1] = 0;
        level[ch] = ch ? -3000 : 8000;
        app_init(&a, &io, mode);
        run(&a, 100);
        assert(reads[ch] == 100 && reads[!ch] == 0);   /* other cell never read */
        assert(scale_counts(&a.scale[ch]) == level[ch]); /* sign extension */
        assert(scale_zero(&a.scale[ch]));
        level[ch] += 500000;                           /* 500 g */
        run(&a, 100);
        assert(scale_calibrate(&a.scale[ch], 500));
        assert(scale_net_g(&a.scale[ch]) == 500);
        assert(scale_tare(&a.scale[ch]) && scale_net_g(&a.scale[ch]) == 0);
        assert(a.scale[!ch].n == 0);
    }

    /* Two-channel mode keeps the channels apart. */
    level[0] = 1111; level[1] = 2222;
    app_init(&a, &io, LC_BOTH);
    run(&a, 400);
    assert(scale_counts(&a.scale[0]) == 1111 && scale_counts(&a.scale[1]) == 2222);

    /* Modbus registers and refusals. */
    assert(req(&a, 6, 0, 1, tx) == 8 && a.mode == LC_CH1_ONLY);
    run(&a, 100);
    assert(req(&a, 3, 20, 1, tx) == 7 && tx[4] == 0);  /* CH2 disabled */
    assert(req(&a, 3, 10, 1, tx) == 7 && (tx[4] & 3) == 3);
    assert(req(&a, 6, 1, 11, tx) == 5 && tx[1] == 0x86); /* zero CH2 refused */

    /* Console commands: calibration, zero, tare, gain and rate. */
    char out_s[256];
    offset_cals = 0;
    app_init(&a, &io, LC_CH1_ONLY);
    assert(g1 == 1 && g0 == 1 && fast == 1);           /* 128, 80 SPS */
    level[0] = 1000; run(&a, 100);
    assert(offset_cals == 1);
    cli_exec(&a, "zero", out_s, sizeof out_s);  assert(!strncmp(out_s, "OK", 2));
    level[0] = 2001000; run(&a, 100);
    cli_exec(&a, "cal 2000", out_s, sizeof out_s); assert(!strncmp(out_s, "OK", 2));
    cli_exec(&a, "w", out_s, sizeof out_s);     assert(strstr(out_s, "net=2000 g"));
    cli_exec(&a, "raw", out_s, sizeof out_s);   assert(strstr(out_s, "last=2001000"));
    level[0] = 1000 + 50000; run(&a, 100);             /* 50 g drift */
    cli_exec(&a, "z", out_s, sizeof out_s);     assert(!strncmp(out_s, "OK", 2));
    assert(scale_net_g(&a.scale[0]) == 0 && a.scale[0].zero_counts == 1000);
    level[0] = 1000 + 500000; run(&a, 100);            /* outside 2 % */
    cli_exec(&a, "z", out_s, sizeof out_s);     assert(!strncmp(out_s, "ERR", 3));
    assert(scale_net_g(&a.scale[0]) == 450);
    cli_exec(&a, "tare", out_s, sizeof out_s);  assert(a.scale[0].tare_g == 450);
    cli_exec(&a, "tare", out_s, sizeof out_s);  assert(a.scale[0].tare_g == 0);
    cli_exec(&a, "tare 123", out_s, sizeof out_s); assert(a.scale[0].tare_g == 125);
    cli_exec(&a, "w", out_s, sizeof out_s);     assert(strstr(out_s, "net=325 g PT=125 g"));
    cli_exec(&a, "tare ch1", out_s, sizeof out_s); assert(a.scale[0].tare_g == 0);
    cli_exec(&a, "tare 20000", out_s, sizeof out_s); assert(!strncmp(out_s, "ERR", 3));
    cli_exec(&a, "rate 10", out_s, sizeof out_s); assert(fast == 0 && a.scale[0].calibrated);
    cli_exec(&a, "gain 64", out_s, sizeof out_s); assert(g1 == 1 && g0 == 0 && !a.scale[0].calibrated);
    cli_exec(&a, "gain 5", out_s, sizeof out_s);  assert(!strncmp(out_s, "ERR", 3));
    cli_exec(&a, "cal x", out_s, sizeof out_s);   assert(!strncmp(out_s, "ERR", 3));

    /* 8 x 4 step response: nothing until full, then settles after 29 samples */
    scale_t f;
    scale_init(&f);
    for (int i = 0; i < 28; i++) scale_push(&f, 0);
    assert(f.hist_n == 0);
    scale_push(&f, 0);
    assert(f.hist_n == 1);
    for (int i = 0; i < 28; i++) scale_push(&f, 80000);
    assert(scale_counts(&f) < 80000);
    scale_push(&f, 80000);
    assert(scale_counts(&f) == 80000);
    cli_exec(&a, "filter 16 2", out_s, sizeof out_s); assert(a.scale[1].taps == 16);
    cli_exec(&a, "filter 33 1", out_s, sizeof out_s); assert(!strncmp(out_s, "ERR", 3));

    puts("all tests passed");
    return 0;
}
