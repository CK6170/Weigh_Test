/**
 * @file  test.c
 * PC tests against a simulated ADS1232. assert() stops at the first failure.
 */
#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <string.h>
#include "cli.h"
#include "storage.h"

/* Simulated ADS1232 */
static int32_t level[2] = { 8000, -3000 };
static int sel, clk, pulses, reads[2], out_bit, fresh, offset_cals, g1, g0, fast;
static uint32_t word, now;
static int busy, adc_state;   /* 0 = working, 1 = silent, 2 = DOUT stuck low */

/* Fake SCLK: shifts out level[sel], counts reads and offset calibrations. */
static void m_sclk(int v)
{
    if (v && !clk && pulses == 0 && !fresh) offset_cals++;   /* 26th clock */
    else if (v && !clk) {
        fresh = 0;
        if (pulses == 0) word = (uint32_t)level[sel] & 0xFFFFFF;
        out_bit = pulses < 24 ? (word >> (23 - pulses)) & 1 : 1;
        if (++pulses == 25) { pulses = 0; reads[sel]++; busy = 1; }
    }
    clk = v;
}
static void m_pdwn(int v) { (void)v; }
static void m_a0(int v) { sel = v; }
static int  m_dout(void)
{
    if (adc_state == 2) return 0;
    if (!clk) {
        fresh = 1;
        if (busy) { busy = 0; return 1; }     /* high right after a read */
        return adc_state == 1;
    }
    return out_bit;
}
static uint32_t m_millis(void) { return now; }
static void m_gain(int a, int b) { g1 = a; g0 = b; }
static void m_speed(int f) { fast = f; }
static void m_delay(uint32_t u) { (void)u; }
static const ads1232_io_t io = { m_sclk, m_pdwn, m_a0, m_dout, m_delay, m_gain, m_speed, m_millis };

/* Fake flash; fail_write simulates a power cut in the middle of a save. */
static uint8_t flash[2][STORAGE_PAGE_SIZE];
static int fail_write;
static void f_read(int p, void *d, size_t n) { memcpy(d, flash[p], n); }
static bool f_erase(int p) { memset(flash[p], 0xFF, sizeof flash[p]); return true; }
static bool f_write(int p, const void *s, size_t n)
{
    memcpy(flash[p], s, fail_write ? n / 2 : n);
    return !fail_write;
}
static const storage_io_t store = { f_read, f_erase, f_write };

static app_t a;
static char reply[768];
static void run(void) { for (int i = 0; i < 100; i++) { now += 12; app_poll(&a); } }
/* Run a command; true if the reply contains expect. */
static int cmd(const char *line, const char *expect)
{
    cli_exec(&a, line, reply, sizeof reply);
    for (const unsigned char *p = (const unsigned char *)reply; *p; p++)
        assert(!isupper(*p));
    return strstr(reply, expect) != NULL;
}

int main(void)
{
    /* each channel on its own: the other is never read */
    for (int ch = 1; ch <= 2; ch++) {
        reads[0] = reads[1] = 0;
        app_init(&a, &io, ch);
        run();
        assert(reads[ch - 1] >= 99 && reads[2 - ch] == 0);   /* 1 poll is busy after offset cal */
        assert(scale_counts(&a.scale[ch - 1]) == level[ch - 1]);
    }

    offset_cals = 0;
    app_init(&a, &io, 1);
    assert(g1 == 1 && g0 == 1 && fast == 1);          /* 128, 80 SPS */
    level[0] = 1000; run();
    assert(offset_cals == 1);
    assert(cmd("help", "eeprom") && cmd("x", "no eeprom") && cmd("n", "no eeprom"));
    assert(cmd("zero", "ok"));
    level[0] = 2001000; run();
    assert(cmd("cal 2000", "ok"));
    assert(cmd("w", "net=2000 g"));
    assert(cmd("b", "last=2001000"));
    {
        char report[512], raw[128], weight[256], both[512];
        cli_exec(&a, "b", raw, sizeof raw);
        cli_exec(&a, "w", weight, sizeof weight);
        snprintf(both, sizeof both, "%s%s", raw, weight);
        uint32_t saved_now = now;
        assert(cmd("stream b", "ok stream b"));
        now += 249; assert(!cli_stream_poll(&a, report, sizeof report));
        now++; assert(cli_stream_poll(&a, report, sizeof report));
        assert(!strcmp(report, raw));
        assert(cmd("stream w", "ok stream w"));
        now += 250; assert(cli_stream_poll(&a, report, sizeof report));
        assert(!strcmp(report, weight));
        assert(cmd("stream both", "ok stream both"));
        now += 250; assert(cli_stream_poll(&a, report, sizeof report));
        assert(!strcmp(report, both));
        now += 1000; assert(cli_stream_poll(&a, report, sizeof report));
        assert(!cli_stream_poll(&a, report, sizeof report));
        assert(cmd("stream b extra", "err") && a.stream_mode == CLI_STREAM_BOTH);
        assert(cmd("stream", "err") && a.stream_mode == CLI_STREAM_BOTH);
        assert(cmd("stream invalid", "err") && a.stream_mode == CLI_STREAM_BOTH);
        now = UINT32_MAX - 100u;
        assert(cmd("stream b", "ok stream b"));
        now += 249; assert(!cli_stream_poll(&a, report, sizeof report));
        now++; assert(cli_stream_poll(&a, report, sizeof report));
        assert(cmd("stream off", "ok stream off"));
        now += 250; assert(!cli_stream_poll(&a, report, sizeof report));
        now = saved_now;
    }
    level[0] = 1000 + 50000; run();                   /* 50 g drift */
    assert(cmd("z", "ok") && cmd("w", "net=0 g"));
    level[0] = 1000 + 500000; run();                  /* outside 2 % */
    assert(cmd("z", "err") && cmd("w", "net=450 g"));
    assert(cmd("t", "ok") && a.scale[0].tare_g == 450);
    assert(cmd("t", "ok") && a.scale[0].tare_g == 0);
    assert(cmd("t 123", "ok") && cmd("w", "net=325 g pt=125 g"));

    /* channel switching keeps each calibration */
    level[1] = -3000;
    assert(cmd("ch 2", "ok") && a.scale[1].n == 0);
    run();
    assert(cmd("w", "ch2 not calibrated"));
    assert(cmd("ch 1", "ok")); run();
    assert(cmd("w", "ch1 net=325 g"));
    assert(cmd("ch 3", "err") && cmd("mode 3", "err"));

    /* filter presets and custom shape */
    static const int shape[5][2] = { {3,4}, {4,3}, {6,2}, {4,4}, {8,4} };
    for (int i = 0; i < 5; i++) {
        char line[16];
        snprintf(line, sizeof line, "filter %d", i);
        assert(cmd(line, "ok"));
        assert(a.scale[0].taps == shape[i][0] && a.scale[0].stages == shape[i][1]);
    }
    assert(cmd("filter 5", "err") && cmd("filter 16 2", "ok") && cmd("filter 33 1", "err"));

    assert(cmd("rate 10", "ok") && fast == 0 && a.scale[0].calibrated);
    assert(cmd("gain 64", "ok") && g1 == 1 && g0 == 0 && !a.scale[0].calibrated);
    assert(a.scale[0].taps == 16);                    /* filter survives gain change */
    assert(cmd("gain 5", "err") && cmd("cal x", "err"));

    /* 8 x 4 step response: nothing until full, settled after 29 samples */
    scale_t f;
    scale_init(&f);
    scale_set_filter(&f, 8, 4);
    for (int i = 0; i < 28; i++) scale_push(&f, 0);
    assert(f.hist_n == 0);
    scale_push(&f, 0);
    assert(f.hist_n == 1);
    for (int i = 0; i < 28; i++) scale_push(&f, 80000);
    assert(scale_counts(&f) < 80000);
    scale_push(&f, 80000);
    assert(scale_counts(&f) == 80000);

    /* calibrate, restart, and find everything again */
    memset(flash, 0xFF, sizeof flash);
    app_init(&a, &io, 1);
    assert(!storage_start(&a, &store));
    level[0] = 1000; run(); assert(cmd("zero", "ok"));
    level[0] = 2001000; run(); assert(cmd("cal 2000", "saved"));
    assert(cmd("filter 4", "ok") && cmd("rate 10", "ok") && cmd("save", "ok"));
    app_init(&a, &io, 2);
    assert(storage_start(&a, &store));
    assert(a.ch == 0 && a.sps == 10 && a.taps == 8 && a.stages == 4 && a.gain == 128);
    assert(a.initial_zero[0] == INITIAL_ZERO_PENDING);
    for (int i = 0; i < 15; i++) { now += 12; app_poll(&a); }
    assert(cmd("w", "initial zero pending"));
    run();
    assert(a.initial_zero[0] == INITIAL_ZERO_DONE);
    assert(cmd("w", "net=0 g") && strstr(reply, "center zero"));
    assert(app_set_filter(&a, 8, 4));
    now += 12; app_poll(&a);
    assert(cmd("w", "filter settling"));
    run();

    /* an interrupted save keeps the previous record */
    fail_write = 1;
    assert(cmd("cal 2000", "save failed"));
    assert(cmd("filter 1", "ok") && cmd("save", "err"));
    fail_write = 0;
    app_init(&a, &io, 1);
    assert(storage_start(&a, &store) && a.taps == 8);

    assert(cmd("defaults", "defaults yes"));
    assert(cmd("defaults yes", "ok"));
    app_init(&a, &io, 1);
    assert(storage_start(&a, &store) && a.sps == 80 && !a.scale[0].calibrated);

    /* EEPROM views and the signature */
    assert(cmd("x", "sig=0x4826") && strstr(reply, "active"));
    assert(cmd("n", "000: 26 48 02 00"));
    assert(strstr(reply, "010:"));
    assert(cmd("x", "zcal=") && strstr(reply, "factor=") && strstr(reply, "filter="));
    assert(cmd("filter 2", "ok") && cmd("info", "filter=2(6x2)"));
    assert(cmd("filter 16 2", "ok") && cmd("info", "filter=custom(16x2)"));
    flash[0][0] = flash[1][0] = 0;             /* damage the signature */
    app_init(&a, &io, 1);
    assert(!storage_start(&a, &store));
    assert(a.sps == 80 && a.taps == FILTER_TAPS && !a.scale[0].calibrated);
    assert(cmd("x", "bad signature"));
    assert(cmd("raw", "err") && cmd("tare", "err"));

    /* shift and divide paths: exact for constant negative full scale */
    static const int t[] = { 1, 3, 4, 6, 8, 32 };
    for (int i = 0; i < 6; i++) {
        scale_set_filter(&f, t[i], 4);
        for (int k = 0; k < 200; k++) scale_push(&f, -0x800000);
        assert(scale_counts(&f) == -0x800000);
    }

    /* Initial zero limits use signed weight, including reversed wiring. */
    for (int sign = -1; sign <= 1; sign += 2) {
        static const int counts[] = { -750001, -750000, 2250000, 2250001 };
        for (int i = 0; i < 4; i++) {
            scale_init(&f);
            assert(scale_set_filter(&f, 1, 1));
            f.calibrated = true;
            f.counts_per_g = (float)(sign * 1000);
            for (int j = 0; j < STABLE_LEN; j++) scale_push(&f, sign * counts[i]);
            assert(scale_initial_zero(&f) == (i == 1 || i == 2));
            assert(f.zero_offset == ((i == 1 || i == 2) ? sign * counts[i] : 0));
        }
    }

    /* Center is based on unrounded gross weight; tracking is rate limited. */
    scale_init(&f);
    assert(scale_set_filter(&f, 1, 1));
    f.calibrated = true;
    f.counts_per_g = 1000.0f;
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1250);
    assert(scale_center_zero(&f));
    scale_push(&f, 1251);
    assert(!scale_center_zero(&f));
    scale_track_zero(&f, 1000);
    scale_track_zero(&f, 1100);
    assert(f.zero_offset == 250);
    f.tare_g = 5;
    scale_track_zero(&f, 1200);
    assert(f.zero_offset == 250);
    f.tare_g = 0;
    scale_track_zero(&f, 2200);
    assert(f.zero_offset == 250);

    /* Tracking never crosses the operating-zero bound, in either direction. */
    for (int sign = -1; sign <= 1; sign += 2) {
        scale_init(&f);
        assert(scale_set_filter(&f, 1, 1));
        f.calibrated = true;
        f.counts_per_g = (float)(sign * 1000);
        f.zero_offset = sign * 299900;
        for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, sign * 300500);
        scale_track_zero(&f, 1000);
        scale_track_zero(&f, 2000);
        assert(f.zero_offset == sign * 300000);
        scale_track_zero(&f, 3000);
        assert(f.zero_offset == sign * 300000);
    }

    /* Fractional count credit preserves the rate limit at low sensitivity. */
    scale_init(&f);
    assert(scale_set_filter(&f, 1, 1));
    f.calibrated = true;
    f.counts_per_g = 1.0f;
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 2);
    scale_track_zero(&f, 1000);
    for (int i = 1; i <= 3; i++) scale_track_zero(&f, 1000 + (uint32_t)i * 100);
    assert(f.zero_offset == 0);
    scale_track_zero(&f, 1400);
    assert(f.zero_offset == 1);
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 4);
    scale_track_zero(&f, 1500);     /* outside the 0.5-division tracking band */
    scale_track_zero(&f, 2500);
    assert(f.zero_offset == 1);

    /* Startup zero is decided once; an out-of-range load stays visible. */
    app_init(&a, &io, 1);
    level[0] = 1000; run(); assert(cmd("zero", "ok"));
    level[0] = 2001000; run(); assert(cmd("cal 2000", "ok"));
    memset(flash, 0xFF, sizeof flash);
    a.store = &store;
    assert(storage_save(&a));
    app_init(&a, &io, 1);
    assert(storage_start(&a, &store));
    level[0] = -0x800000; run();
    assert(a.initial_zero[0] == INITIAL_ZERO_PENDING && cmd("w", "adc saturated"));
    level[0] = 2252000; run();
    assert(a.initial_zero[0] == INITIAL_ZERO_OUT_OF_RANGE);
    assert(cmd("w", "zero error") && cmd("t", "err"));
    level[0] = 0x7FFFFF; run(); assert(cmd("w", "adc saturated"));
    level[0] = 101000; run();
    assert(a.initial_zero[0] == INITIAL_ZERO_DONE && cmd("w", "net=0 g"));
    assert(cmd("z", "ok") && a.initial_zero[0] == INITIAL_ZERO_NONE);

    /* "z" and tracking are centred on the initial zero, not on zcal */
    {
        memset(flash, 0xFF, sizeof flash);
        app_init(&a, &io, 1);
        assert(!storage_start(&a, &store));
        level[0] = 1000; level[1] = 1000; run();
        assert(cmd("zero", "ok")); level[0] = 2001000; run(); assert(cmd("cal 2000", "ok"));
        assert(cmd("ch 2", "ok")); run(); assert(cmd("zero", "ok"));
        level[1] = 2001000; run(); assert(cmd("cal 2000", "ok") && cmd("ch 1", "ok"));
        assert(cmd("save", "ok"));
        level[0] = 1000 + 1000000;                    /* 1000 g at power-up */
        level[1] = 1000 + 500000;
        app_init(&a, &io, 1);
        assert(storage_start(&a, &store));
        run();
        assert(a.initial_zero[0] == INITIAL_ZERO_DONE && cmd("w", "net=0 g"));
        level[0] += 100000; run();                    /* +100 g: inside 2 % */
        assert(cmd("z", "ok") && cmd("w", "net=0 g"));
        level[0] = 1000 + 1000000 + 400000; run();    /* 400 g above initial zero */
        assert(cmd("z", "err"));

        /* channel 2 is zeroed when first selected, and only then */
        assert(a.initial_zero[1] == INITIAL_ZERO_PENDING);
        assert(cmd("ch 2", "ok")); run();
        assert(a.initial_zero[1] == INITIAL_ZERO_DONE && cmd("w", "net=0 g"));
        level[1] += 1000000; run();
        assert(cmd("ch 1", "ok")); run(); assert(cmd("ch 2", "ok")); run();
        assert(cmd("w", "net=1000 g"));
    }

    /* tracking still works around a large initial zero */
    scale_init(&f);
    assert(scale_set_filter(&f, 1, 1));
    f.calibrated = true;
    f.counts_per_g = 1000.0f;
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1000000);
    assert(scale_initial_zero(&f));
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1001000);
    scale_track_zero(&f, 1000);
    scale_track_zero(&f, 1200);
    assert(f.zero_offset == 1000500);

    /* stream raw: every conversion, numbered; the oldest is dropped */
    {
        char report[64];
        app_init(&a, &io, 1);
        level[0] = 1234; run();
        assert(cmd("stream raw", "ok stream raw"));
        assert(!cli_stream_poll(&a, report, sizeof report));
        int got = 0;
        for (int i = 0; i < 40; i++) {
            now += 12; app_poll(&a);
            while (cli_stream_poll(&a, report, sizeof report)) {
                char want[32];
                snprintf(want, sizeof want, "%d,1234\r\n", got++);
                assert(!strcmp(report, want));
            }
        }
        assert(got >= 39);
        for (int i = 0; i < 20; i++) { now += 12; app_poll(&a); }
        assert(cli_stream_poll(&a, report, sizeof report));
        unsigned long first; assert(sscanf(report, "%lu,", &first) == 1);
        assert(first >= (unsigned long)got + 11);      /* gap shows the loss */
        assert(cmd("stream off", "ok"));
        assert(!cli_stream_poll(&a, report, sizeof report));
    }

    /* ADC faults: silent, stuck low, and recovery */
    for (int fault = 1; fault <= 2; fault++) {
        now = 0xFFFFF000u;                      /* counter wraps during the test */
        app_init(&a, &io, 1);
        level[0] = 1000; run(); assert(cmd("zero", "ok"));
        level[0] = 2001000; run(); assert(cmd("cal 2000", "ok") && !a.adc_fault);
        adc_state = fault; run(); run();
        assert(a.adc_fault && cmd("w", "adc error") && cmd("info", "adc=error") && cmd("z", "err"));
        {
            char report[128];
            assert(cmd("stream w", "ok stream w"));
            now += CLI_STREAM_INTERVAL_MS;
            assert(cli_stream_poll(&a, report, sizeof report) && strstr(report, "adc error"));
            assert(cmd("stream off", "ok stream off"));
        }
        adc_state = 0; run();
        assert(!a.adc_fault && cmd("w", "net=2000 g"));
    }

    puts("all tests passed");
    return 0;
}
