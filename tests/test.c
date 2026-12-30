/**
 * @file  test.c
 * PC tests against a simulated ADS1232. assert() stops at the first failure.
 */
#include <assert.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "cli.h"
#include "storage.h"

void test_uart(void);
void test_sim_noise(void);
void test_sim_reboot(void);
void test_sim_stream_rate(void);

/* Simulated ADS1232 */
static int32_t level[2] = { 8000, -3000 };
static int sel, clk, pulses, reads[2], out_bit, fresh, offset_cals, g1, g0, fast;
static int pdwn_high, pdwn_rises, a0_writes, a0_low_writes, a0_powered_changes;
static uint32_t word, now;
static int busy, adc_state;   /* 0 = working, 1 = silent, 2 = DOUT stuck low */

/** Shift out level[sel] and count simulated reads and offset calibrations. */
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
/** Record simulated power-down level and rising edges. */
static void m_pdwn(int v) { if (v && !pdwn_high) pdwn_rises++; pdwn_high = v; }
/** Select a channel and record selection changes while powered. */
static void m_a0(int v)
{
    a0_writes++;
    if (!v) a0_low_writes++;
    if (v != sel && pdwn_high) a0_powered_changes++;
    sel = v;
}
/** Return simulated data/ready state, including injected ADC faults. */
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
/** @return the fake millisecond tick. */
static uint32_t m_millis(void) { return now; }
/** Record the simulated ADC gain pin levels. */
static void m_gain(int a, int b) { g1 = a; g0 = b; }
/** Record the simulated ADC speed pin level. */
static void m_speed(int f) { fast = f; }
/** Ignore microsecond timing in the PC ADC model. */
static void m_delay(uint32_t u) { (void)u; }
static const ads1232_io_t io = { m_sclk, m_pdwn, m_a0, m_dout, m_delay, m_gain, m_speed, m_millis };

/* Fake flash; fail_write simulates a power cut in the middle of a save. */
static uint8_t flash[2][STORAGE_PAGE_SIZE];
/* wrong_valid_write injects a different but CRC-valid record to test readback. */
static int fail_write, wrong_valid_write, fail_erase_page = -1;
/** Read n bytes from the fake flash page. */
static void f_read(int p, void *d, size_t n) { memcpy(d, flash[p], n); }
/** Erase a fake flash page unless an erase failure is injected. */
static bool f_erase(int p)
{
    if (p == fail_erase_page) return false;
    memset(flash[p], 0xFF, sizeof flash[p]);
    return true;
}
/** Replace the last four record bytes with the CRC of the preceding bytes. */
static void f_update_crc(int p, size_t n)
{
    uint32_t crc = 0xffffffffu;
    for (size_t i = 0; i < n - 4; i++) {
        crc ^= flash[p][i];
        for (int bit = 0; bit < 8; bit++)
            crc = (crc >> 1) ^ (0xedb88320u & (0u - (crc & 1u)));
    }
    crc = ~crc;
    memcpy(flash[p] + n - 4, &crc, sizeof crc);
}
/**
 * Write a fake flash record, optionally injecting a partial write or a
 * different CRC-valid record to exercise readback verification.
 */
static bool f_write(int p, const void *s, size_t n)
{
    memcpy(flash[p], s, fail_write ? n / 2 : n);
    if (wrong_valid_write) {
        flash[p][n - 8] ^= 1;
        f_update_crc(p, n);
    }
    return !fail_write;
}
static const storage_io_t store = { f_read, f_erase, f_write };

static app_t a;
static char reply[768];
/** Set a test scale's span and its derived reciprocal together. */
static void set_test_span(scale_t *s, float span)
{
    s->span = span;
    s->inv_span = 1.0f / span;
}
/** Advance the fake clock and poll the application 100 times. */
static void run(void) { for (int i = 0; i < 100; i++) { now += 12; app_poll(&a); } }
/** Run a command, assert lowercase output and check for the expected text. */
static int cmd(const char *line, const char *expect)
{
    cli_exec(&a, line, reply, sizeof reply);
    for (const unsigned char *p = (const unsigned char *)reply; *p; p++)
        assert(!isupper(*p));
    return strstr(reply, expect) != NULL;
}

/** Run the portable logic, storage, simulator and UART PC regression tests. */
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
    /* Identification is exact and read-only, even while streaming or faulted. */
    {
        app_t probe = a, before;
        for (int mode = CLI_STREAM_OFF; mode <= CLI_STREAM_RAW; mode++) {
            probe.stream_mode = (cli_stream_mode_t)mode;
            probe.storage_fault = probe.adc_fault = mode != CLI_STREAM_OFF;
            probe.channel_locked = true;
            memcpy(&before, &probe, sizeof before);
            cli_exec(&probe, "id", reply, sizeof reply);
            assert(!strcmp(reply, "id weigh_test protocol=1\r\n"));
            assert(!memcmp(&probe, &before, sizeof probe));
            cli_exec(&probe, "id extra", reply, sizeof reply);
            assert(!strcmp(reply, "err, type: id\r\n"));
            cli_exec(&probe, "id extra more", reply, sizeof reply);
            assert(!strcmp(reply, "err, type: id\r\n"));
            assert(!memcmp(&probe, &before, sizeof probe));
        }
        assert(cmd("help", "info | id"));
    }
    level[0] = 1000; run();
    assert(offset_cals == 1);
    assert(cmd("help", "eeprom") && cmd("x", "no eeprom") && cmd("n", "no eeprom"));
    assert(cmd("zero", "ok"));
    level[0] = 2001000; run();
    assert(cmd("cal 2000", "not saved (no storage)"));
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
    assert(!storage_start(&a, &io, 1, &store));
    level[0] = 1000; run(); assert(cmd("zero", "ok"));
    level[0] = 2001000; run(); assert(cmd("cal 2000", "saved"));
    assert(cmd("filter 4", "ok") && cmd("rate 10", "ok") && cmd("save", "ok"));
    assert(storage_start(&a, &io, 2, &store));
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

    /* Calibration stages zero without changing or saving the active calibration. */
    assert(cmd("cal 2000", "err"));
    for (int sign = -1; sign <= 1; sign += 2) {
        level[0] = sign < 0 ? -0x800000 : 0x7FFFFF;
        run();
        assert(cmd("zero", "err"));
        assert(!a.scale[0].calibration_pending && a.scale[0].zero_counts == 1000);
    }
    level[0] = 101000; run();
    assert(cmd("t 123", "ok"));
    int32_t old_offset = a.scale[0].zero_offset, old_ref = a.scale[0].zero_ref;
    assert(cmd("zero", "ok") && cmd("w", "calibration pending"));
    assert(a.scale[0].calibrated && a.scale[0].zero_counts == 1000 &&
           a.scale[0].span == 1.0f / 1000.0f);
    assert(a.scale[0].zero_offset == old_offset && a.scale[0].zero_ref == old_ref &&
           a.scale[0].tare_g == 125 && a.scale[0].preset_tare);
    assert(cmd("z", "err") && cmd("t", "err") && cmd("t 123", "err"));
    {
        char report[128];
        assert(cmd("stream w", "ok")); now += CLI_STREAM_INTERVAL_MS;
        assert(cli_stream_poll(&a, report, sizeof report) && strstr(report, "calibration pending"));
        assert(cmd("stream off", "ok"));
    }
    assert(cmd("save", "ok"));             /* saves the old calibration */
    assert(storage_start(&a, &io, 1, &store) && !a.scale[0].calibration_pending);
    assert(a.scale[0].zero_counts == 1000 && a.scale[0].span == 1.0f / 1000.0f);
    run();

    /* A failed calibration save keeps the old calibration and permits cancellation. */
    assert(cmd("t 123", "ok"));
    old_offset = a.scale[0].zero_offset; old_ref = a.scale[0].zero_ref;
    assert(cmd("zero", "ok"));
    level[0] = 0x7FFFFF; run();
    assert(cmd("cal 2000", "err") && a.scale[0].calibration_zero_valid);
    level[0] = 3101000; run();
    fail_write = 1;
    assert(cmd("cal 2000", "err cal") && strstr(reply, "save failed"));
    assert(a.scale[0].zero_counts == 1000 && a.scale[0].span == 1.0f / 1000.0f);
    assert(cmd("w", "calibration pending"));
    assert(cmd("filter 1", "ok") && cmd("save", "err"));
    assert(cmd("cal cancel", "ok") && !a.scale[0].calibration_pending);
    assert(a.scale[0].zero_offset == old_offset && a.scale[0].zero_ref == old_ref &&
           a.scale[0].tare_g == 125 && a.scale[0].preset_tare);
    fail_write = 0;
    assert(storage_start(&a, &io, 1, &store) && a.taps == 8);
    assert(a.scale[0].zero_counts == 1000 && a.scale[0].span == 1.0f / 1000.0f);
    assert(a.channel_locked && a.storage_fault && cmd("unlock yes", "saved"));

    /* A failed save can be retried; both values are activated and restored together. */
    level[0] = 101000; run(); assert(cmd("zero", "ok"));
    level[0] = 3101000; run();
    fail_write = 1;
    assert(cmd("cal 2000", "save failed") && a.scale[0].calibration_pending);
    fail_write = 0;
    assert(cmd("cal 2000", "saved"));
    assert(a.scale[0].zero_counts == 101000 && a.scale[0].span == 1.0f / 1500.0f);
    assert(storage_start(&a, &io, 1, &store));
    assert(a.scale[0].zero_counts == 101000 && a.scale[0].span == 1.0f / 1500.0f);

    /* ADC recovery, a rate change, or a failed re-zero requires a new zero. */
    level[0] = 101000; run(); assert(cmd("zero", "ok"));
    assert(cmd("rate 80", "ok")); run();
    assert(cmd("cal 2000", "repeat zero") && cmd("zero", "ok"));
    adc_state = 1; run(); run();
    assert(a.adc_fault);
    adc_state = 0; run();
    assert(!a.adc_fault && cmd("w", "calibration pending"));
    assert(cmd("cal 2000", "repeat zero") && cmd("zero", "ok"));
    level[0] = 0x7FFFFF; run(); assert(cmd("zero", "err"));
    level[0] = 3101000; run(); assert(cmd("cal 2000", "repeat zero"));
    assert(cmd("cal cancel", "ok"));

    assert(cmd("defaults", "defaults yes"));
    assert(cmd("defaults yes", "ok"));
    assert(storage_start(&a, &io, 1, &store) && a.sps == 80 && !a.scale[0].calibrated);

    /* EEPROM views and the signature */
    assert(cmd("x", "sig=0x4826") && strstr(reply, "active"));
    assert(cmd("n", "000: 26 48 05 00"));
    assert(strstr(reply, "010:"));
    assert(cmd("x", "zcal=") && strstr(reply, "span=") &&
           strstr(reply, "g/count") && strstr(reply, "filter="));
    assert(cmd("filter 2", "ok") && cmd("info", "filter=2(6x2)"));
    assert(cmd("filter 16 2", "ok") && cmd("info", "filter=custom(16x2)"));
    flash[0][0] = flash[1][0] = 0;             /* damage the signature */
    assert(!storage_start(&a, &io, 1, &store));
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
            set_test_span(&f, 1.0f / ((float)(sign * 1000)));
            for (int j = 0; j < STABLE_LEN; j++) scale_push(&f, sign * counts[i]);
            assert(scale_initial_zero(&f) == (i == 1 || i == 2));
            assert(f.zero_offset == ((i == 1 || i == 2) ? sign * counts[i] : 0));
        }
    }

    /* Operating zero accepts its boundary but not the next count. */
    for (int sign = -1; sign <= 1; sign += 2) {
        scale_init(&f);
        assert(scale_set_filter(&f, 1, 1));
        f.calibrated = true;
        set_test_span(&f, 1.0f / (float)(sign * 1000));
        for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, sign * 300000);
        assert(scale_rezero(&f));
        for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, sign * 300001);
        assert(!scale_rezero(&f));
    }

    /* Calibration uses signed grams per count, including reversed polarity. */
    for (int sign = -1; sign <= 1; sign += 2) {
        scale_calibration_t cal;
        scale_init(&f);
        assert(scale_set_filter(&f, 1, 1));
        for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1000);
        assert(scale_zero(&f));
        for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1000 + sign * 2000000);
        assert(scale_prepare_calibration(&f, 2000, &cal));
        assert(cal.zero_counts == 1000 && cal.span == (float)(sign * 2000) / 2000000.0f);
        scale_apply_calibration(&f, &cal);
        assert(f.span == cal.span && scale_gross_g(&f) == 2000);
    }

    /* Center is based on unrounded gross weight; tracking is rate limited. */
    scale_init(&f);
    assert(scale_set_filter(&f, 1, 1));
    f.calibrated = true;
    set_test_span(&f, 1.0f / (1000.0f));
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
        set_test_span(&f, 1.0f / ((float)(sign * 1000)));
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
    set_test_span(&f, 1.0f / (1.0f));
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
    assert(storage_start(&a, &io, 1, &store));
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
        assert(!storage_start(&a, &io, 1, &store));
        level[0] = 1000; level[1] = 1000; run();
        assert(cmd("zero", "ok")); level[0] = 2001000; run(); assert(cmd("cal 2000", "ok"));
        assert(cmd("ch 2", "ok")); run(); assert(cmd("zero", "ok"));
        level[1] = 2001000; run(); assert(cmd("cal 2000", "ok") && cmd("ch 1", "ok"));
        assert(cmd("save", "ok"));
        level[0] = 1000 + 1000000;                    /* 1000 g at power-up */
        level[1] = 1000 + 500000;
        assert(storage_start(&a, &io, 1, &store));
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
    set_test_span(&f, 1.0f / (1000.0f));
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1000000);
    assert(scale_initial_zero(&f));
    for (int i = 0; i < STABLE_LEN; i++) scale_push(&f, 1001000);
    scale_track_zero(&f, 1000);
    scale_track_zero(&f, 1200);
    assert(f.zero_offset == 1000500);

    /* ADC endpoints are reported separately from gross-weight overload. */
    app_init(&a, &io, 1);
    a.scale[0].calibrated = true;
    set_test_span(&a.scale[0], 1.0f / (1000.0f));
    for (int sign = -1; sign <= 1; sign += 2) {
        level[0] = sign < 0 ? -0x800000 : 0x7fffff;
        run();
        assert(cmd("w", "ch1 adc saturated\r\n") && !strstr(reply, "net="));
        assert(cmd("b", "last="));
        assert(!scale_tare(&a.scale[0]) && !a.scale[0].tare_g);
    }
    {
        char report[128];
        assert(cmd("stream w", "ok"));
        now += CLI_STREAM_INTERVAL_MS;
        assert(cli_stream_poll(&a, report, sizeof report) &&
               !strcmp(report, "ch1 adc saturated\r\n"));
        assert(cmd("stream off", "ok"));
    }
    a.scale[0].calibrated = false;
    assert(cmd("w", "adc saturated"));
    a.scale[0].calibrated = true;
    a.scale[0].calibration_pending = true;
    assert(cmd("w", "adc saturated"));
    a.scale[0].calibration_pending = false;
    set_test_span(&a.scale[0], 1.0f / (100.0f));
    level[0] = (CAPACITY_G + 9 * DIVISION_G) * 100;
    run();
    assert(cmd("w", "net=") && !strstr(reply, "overload"));
    level[0] += DIVISION_G * 100;
    run();
    assert(cmd("w", "overload") && strstr(reply, "net="));

    /* Dual-interval boundaries, gross-selected net rounding, and stability. */
    {
        scale_t multi;
        static const struct { int32_t counts, gross; int division; } cases[] = {
            { 5997000, 5998, 2 }, { 5999000, 6000, 2 },
            { 6000000, 6000, 2 }, { 6000001, 6000, 5 },
            { 6001000, 6000, 5 },
            { 6002000, 6000, 5 }, { 6003000, 6005, 5 },
            { -3000, -4, 2 }
        };
        scale_init(&multi);
        assert(scale_set_filter(&multi, 1, 1));
        multi.calibrated = true;
        set_test_span(&multi, 1.0f / (1000.0f));
        scale_set_interval(&multi, true);
        for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++) {
            scale_push(&multi, cases[i].counts);
            assert(scale_division_g(&multi) == cases[i].division);
            assert(scale_gross_g(&multi) == cases[i].gross);
        }
        scale_flush(&multi);
        for (int i = 0; i < STABLE_LEN; i++) scale_push(&multi, 5997000);
        assert(scale_tare(&multi) && multi.tare_g == 5998 && scale_net_g(&multi) == 0);
        scale_push(&multi, 6005000);
        assert(scale_division_g(&multi) == 5 && scale_net_g(&multi) == 5);
        scale_push(&multi, 5995000);
        assert(scale_division_g(&multi) == 2 && scale_net_g(&multi) == -2);
        multi.tare_g = 0;
        set_test_span(&multi, -1.0f / 1000.0f);
        scale_push(&multi, -6000000);
        assert(scale_division_g(&multi) == 2);
        scale_push(&multi, -6000001);
        assert(scale_division_g(&multi) == 5);
        set_test_span(&multi, 1.0f / 1000.0f);
        scale_flush(&multi);
        for (int i = 0; i < STABLE_LEN; i++)
            scale_push(&multi, i & 1 ? 6004500 : 6000500);
        assert(scale_stable(&multi));
        scale_push(&multi, 5999500);
        assert(!scale_stable(&multi));
        set_test_span(&multi, 1.0f / (-1000.0f));
        scale_flush(&multi);
        for (int i = 0; i < STABLE_LEN; i++)
            scale_push(&multi, i & 1 ? -6004500 : -6000500);
        assert(scale_stable(&multi));
        scale_push(&multi, -5999500);
        assert(!scale_stable(&multi));
    }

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

    /* A stuck-low ADC is reset immediately, with bounded retries. */
    app_init(&a, &io, 1);
    run();
    int saved_pdwn_rises = pdwn_rises;
    adc_state = 2; now += 12; app_poll(&a);
    assert(a.adc_fault && a.adc_cal && pdwn_rises == saved_pdwn_rises + 2);
    int saved_reads = reads[0];
    now += ADC_TIMEOUT_MS; app_poll(&a);
    assert(pdwn_rises == saved_pdwn_rises + 2 && reads[0] == saved_reads);
    now++; app_poll(&a);
    assert(pdwn_rises == saved_pdwn_rises + 4);
    adc_state = 0; run();
    assert(!a.adc_fault);

    /* A conversion already ready after reset can recover without a seen high. */
    app_init(&a, &io, 1);
    run();
    adc_state = 2; now += 12; app_poll(&a);
    adc_state = 0; busy = 0;
    now += ADC_TIMEOUT_MS; app_poll(&a);
    assert(a.adc_fault);
    now++; app_poll(&a);
    assert(!a.adc_fault);

    /* A stuck-low read immediately after a timeout does not reset twice. */
    app_init(&a, &io, 1);
    run();
    saved_pdwn_rises = pdwn_rises;
    adc_state = 1; now += ADC_TIMEOUT_MS + 1; app_poll(&a);
    assert(a.adc_fault && pdwn_rises == saved_pdwn_rises + 2);
    adc_state = 2; now++; app_poll(&a);
    assert(a.adc_fault && pdwn_rises == saved_pdwn_rises + 2);
    adc_state = 0; run();
    assert(!a.adc_fault);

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

    /* Staged zeros and cancellation are independent for each channel. */
    app_init(&a, &io, 1);
    level[0] = 1000; level[1] = -3000;
    run(); assert(cmd("zero", "ok") && cmd("ch 2", "ok"));
    run(); assert(cmd("zero", "ok") && cmd("ch 1", "ok"));
    assert(cmd("w", "calibration pending") && cmd("cal cancel", "ok"));
    assert(cmd("ch 2", "ok") && cmd("w", "calibration pending"));
    assert(cmd("cal cancel", "ok") && cmd("w", "no data yet"));

    /* A saved lock prevents channel changes, including during restart. */
    memset(flash, 0xFF, sizeof flash);
    assert(!storage_start(&a, &io, 1, &store));
    assert(!a.channel_locked && !a.storage_fault);
    assert(cmd("info", "ver=none"));
    assert(cmd("ch 2", "ok") && cmd("lock", "saved"));
    assert(a.channel_locked && cmd("info", "lock=on") && cmd("info", "ver=5"));
    int saved_a0_writes = a0_writes;
    assert(cmd("ch 1", "channel locked") && !app_set_channel(&a, 1));
    assert(cmd("ch 2", "ok") && cmd("defaults yes", "unlock first"));
    assert(a0_writes == saved_a0_writes && a.ch == 1);
    run();
    adc_state = 1; run(); run(); adc_state = 0; run();
    assert(a0_writes == saved_a0_writes && a.channel_locked);

    /* Simulate GPIO reset: the saved channel is selected before ADC power-up. */
    sel = 0;
    a0_writes = a0_low_writes = a0_powered_changes = 0;
    assert(storage_start(&a, &io, 1, &store));
    assert(a.channel_locked && a.ch == 1 && sel == 1);
    assert(a0_writes == 1 && a0_low_writes == 0 && a0_powered_changes == 0);
    fail_write = 1;
    assert(cmd("unlock", "save failed") && a.channel_locked);
    fail_write = 0;
    assert(storage_start(&a, &io, 1, &store) && a.channel_locked && a.ch == 1 &&
           a.storage_fault);
    assert(cmd("unlock", "unlock yes"));
    assert(cmd("unlock yes", "saved") && !a.channel_locked);
    assert(cmd("ch 1", "ok"));
    wrong_valid_write = 1;
    assert(cmd("lock", "save failed") && !a.channel_locked);
    wrong_valid_write = 0;
    fail_write = 1;
    assert(cmd("lock", "save failed") && !a.channel_locked);
    fail_write = 0;
    assert(cmd("lock extra", "err") && !a.channel_locked);
    assert(cmd("lock", "saved") && a.channel_locked);
    sel = 1;
    a0_writes = a0_low_writes = a0_powered_changes = 0;
    assert(storage_start(&a, &io, 2, &store) && a.channel_locked && a.ch == 0);
    assert(a0_writes == 1 && a0_low_writes == 1 && a0_powered_changes == 0);
    assert(cmd("unlock", "saved") && cmd("ch 2", "ok"));

    app_init(&a, &io, 1);
    assert(cmd("lock", "no storage") && !a.channel_locked && cmd("info", "ver=none"));

    /* Interval changes save first, clear tare on both channels and survive reset. */
    assert(cmd("interval dual", "no storage"));
    memset(flash, 0xff, sizeof flash);
    assert(!storage_start(&a, &io, 1, &store));
    level[0] = 1000; run();
    a.scale[0].calibrated = true;
    set_test_span(&a.scale[0], 1.0f / (1000.0f));
    assert(cmd("t 123", "ok") && a.scale[0].tare_g == 125);
    a.scale[1].tare_g = 25;
    a.scale[1].preset_tare = true;
    fail_write = 1;
    assert(cmd("interval dual", "save failed") && !a.scale[0].dual_interval &&
           a.scale[0].tare_g == 125 && a.scale[1].tare_g == 25);
    fail_write = 0;
    assert(cmd("interval dual extra", "err") && !a.scale[0].dual_interval);
    assert(cmd("interval dual", "saved, tare cleared"));
    assert(a.scale[0].dual_interval && a.scale[1].dual_interval &&
           !a.scale[0].tare_g && !a.scale[1].tare_g && !a.scale[1].preset_tare);
    assert(cmd("info", "interval=dual"));
    assert(cmd("t 123", "ok") && a.scale[0].tare_g == 124);
    assert(cmd("interval dual", "saved") && a.scale[0].tare_g == 124);
    assert(storage_start(&a, &io, 1, &store));
    assert(a.scale[0].dual_interval && a.scale[1].dual_interval &&
           a.scale[0].calibrated && a.scale[0].span == 1.0f / 1000.0f);
    assert(cmd("gain 64", "ok") && a.scale[0].dual_interval && a.scale[1].dual_interval);
    a.scale[0].calibration_pending = a.scale[0].calibration_zero_valid = true;
    a.scale[0].tare_g = 124;
    assert(cmd("interval single", "saved, tare cleared, repeat zero"));
    assert(!a.scale[0].dual_interval && !a.scale[1].dual_interval &&
           !a.scale[0].tare_g && !a.scale[0].calibration_zero_valid);
    assert(storage_start(&a, &io, 1, &store) && !a.scale[0].dual_interval);

    /* Existing version-2 calibration records migrate without losing calibration. */
    {
        static const uint8_t legacy[] = {
            0x26, 0x48, 0x02, 0x00, 0x07, 0x00, 0x00, 0x00,
            0x02, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
            0x50, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
            0x04, 0x00, 0x00, 0x00, 0xe8, 0x03, 0x00, 0x00,
            0x00, 0x00, 0x7a, 0x44, 0x01, 0x00, 0x00, 0x00,
            0x48, 0xf4, 0xff, 0xff, 0x00, 0x00, 0xfa, 0x43,
            0x01, 0x00, 0x00, 0x00, 0x51, 0xe3, 0x58, 0xb9
        };
        memset(flash, 0xff, sizeof flash);
        memcpy(flash[0], legacy, sizeof legacy);
        assert(storage_start(&a, &io, 1, &store) && a.ch == 1 && !a.channel_locked);
        assert(cmd("info", "ver=2"));
        assert(a.scale[0].calibrated && a.scale[0].zero_counts == 1000 &&
               a.scale[0].span == 1.0f / 1000.0f);
        assert(a.scale[1].calibrated && a.scale[1].zero_counts == -3000 &&
               a.scale[1].span == 1.0f / 500.0f);
        assert(cmd("lock", "saved"));
        assert(cmd("info", "ver=5"));
        assert(storage_start(&a, &io, 1, &store) && a.channel_locked && a.ch == 1);
        assert(a.scale[1].calibrated && a.scale[1].zero_counts == -3000 &&
               a.scale[1].span == 1.0f / 500.0f);
        flash[1][12] ^= 1;
        assert(storage_start(&a, &io, 1, &store) && a.storage_fault && a.channel_locked);
        assert(cmd("info", "ver=2"));
        level[1] = -3000; run();
        assert(a.initial_zero[1] == INITIAL_ZERO_PENDING);
        assert(cmd("unlock yes", "saved"));
        run();
        assert(a.initial_zero[1] == INITIAL_ZERO_DONE && a.scale[1].zero_counts == -3000);
    }

    /* Version-3 records retain channel lock and calibration when upgraded. */
    {
        static const uint8_t v3[] = {
            0x26, 0x48, 0x03, 0x00, 0x07, 0x00, 0x00, 0x00,
            0x02, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
            0x50, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
            0x04, 0x00, 0x00, 0x00, 0xe8, 0x03, 0x00, 0x00,
            0x00, 0x00, 0x7a, 0x44, 0x01, 0x00, 0x00, 0x00,
            0x48, 0xf4, 0xff, 0xff, 0x00, 0x00, 0xfa, 0x43,
            0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x85, 0xcb, 0x97, 0x80
        };
        memset(flash, 0xff, sizeof flash);
        memcpy(flash[0], v3, sizeof v3);
        assert(storage_start(&a, &io, 1, &store) && a.ch == 1 && a.channel_locked &&
               !a.scale[0].dual_interval && !a.scale[1].dual_interval);
        assert(cmd("info", "ver=3") && a.scale[1].calibrated &&
               a.scale[1].zero_counts == -3000 && a.scale[1].span == 1.0f / 500.0f);
        assert(cmd("interval dual", "saved") && cmd("info", "ver=5"));
        assert(storage_start(&a, &io, 1, &store) && a.channel_locked &&
               a.ch == 1 && a.scale[0].dual_interval && a.scale[1].dual_interval &&
               a.scale[1].calibrated && a.scale[1].zero_counts == -3000);
    }

    /* Version-4 retains both signed calibrations, lock and interval in v5. */
    {
        static const uint8_t v4[] = {
            0x26, 0x48, 0x04, 0x00, 0x07, 0x00, 0x00, 0x00,
            0x02, 0x00, 0x00, 0x00, 0x80, 0x00, 0x00, 0x00,
            0x50, 0x00, 0x00, 0x00, 0x03, 0x00, 0x00, 0x00,
            0x04, 0x00, 0x00, 0x00, 0xe8, 0x03, 0x00, 0x00,
            0x00, 0x00, 0x7a, 0x44, 0x01, 0x00, 0x00, 0x00,
            0x48, 0xf4, 0xff, 0xff, 0x00, 0x00, 0xfa, 0xc3,
            0x01, 0x00, 0x00, 0x00, 0x01, 0x00, 0x00, 0x00,
            0x01, 0x00, 0x00, 0x00, 0x83, 0x15, 0x73, 0x82
        };
        memset(flash, 0xff, sizeof flash);
        memcpy(flash[0], v4, sizeof v4);
        assert(storage_start(&a, &io, 1, &store) && a.ch == 1 && a.channel_locked);
        assert(a.scale[0].dual_interval && a.scale[1].dual_interval);
        assert(a.scale[0].zero_counts == 1000 && a.scale[0].span == 1.0f / 1000.0f);
        assert(a.scale[1].zero_counts == -3000 && a.scale[1].span == -1.0f / 500.0f);
        assert(cmd("info", "ver=4"));
        assert(cmd("x", "span=1.000000e-3 g/count") &&
               strstr(reply, "span=-2.000000e-3 g/count"));
        assert(scale_set_filter(&a.scale[1], 1, 1));
        scale_push(&a.scale[1], -3003000);
        assert(scale_division_g(&a.scale[1]) == 2);
        scale_push(&a.scale[1], -3003001);
        assert(scale_division_g(&a.scale[1]) == 5);
        assert(cmd("save", "ok") && cmd("info", "ver=5"));
        assert(storage_start(&a, &io, 1, &store) && a.ch == 1 && a.channel_locked);
        assert(a.scale[0].dual_interval && a.scale[1].dual_interval);
        assert(a.scale[0].calibrated && a.scale[0].zero_counts == 1000 &&
               a.scale[0].span == 1.0f / 1000.0f);
        assert(a.scale[1].calibrated && a.scale[1].zero_counts == -3000 &&
               a.scale[1].span == -1.0f / 500.0f);

        /* CRC-valid invalid factors fail closed in old and new formats. */
        const float invalid[] = { 0.0f, NAN, INFINITY, 0x1p-149f, 1e-30f, 1e30f };
        for (size_t i = 0; i < sizeof invalid / sizeof invalid[0]; i++) {
            for (int version = 4; version <= 5; version++) {
                memset(flash, 0xff, sizeof flash);
                memcpy(flash[0], v4, sizeof v4);
                flash[0][2] = (uint8_t)version;
                memcpy(flash[0] + 32, &invalid[i], sizeof invalid[i]);
                f_update_crc(0, sizeof v4);
                assert(!storage_start(&a, &io, 1, &store));
                assert(a.storage_fault && a.channel_locked && !a.scale[0].calibrated);
                assert(cmd("x", "invalid record"));
            }
        }
        memset(flash, 0xff, sizeof flash);
        assert(!storage_start(&a, &io, 1, &store));
        scale_calibration_t bad = { 0, NAN };
        assert(!storage_save_calibration(&a, &bad));
        assert(flash[0][0] == 0xff && flash[1][0] == 0xff);
    }

    /* A damaged newer lock record must not silently restore an unlocked channel. */
    memset(flash, 0xff, sizeof flash);
    assert(!storage_start(&a, &io, 1, &store));
    assert(cmd("save", "ok") && cmd("ch 2", "ok") && cmd("lock", "saved"));
    flash[1][12] ^= 1;
    a0_powered_changes = 0;
    assert(storage_start(&a, &io, 2, &store) && a.ch == 0 &&
           a.channel_locked && a.storage_fault && !a0_powered_changes);
    assert(cmd("w", "storage error") && cmd("ch 2", "storage invalid"));
    assert(cmd("unlock yes", "saved") && !a.channel_locked && !a.storage_fault);

    /* Damaged records fail closed until explicitly reset. */
    flash[0][0] = flash[1][0] = 0;
    assert(!storage_start(&a, &io, 1, &store));
    assert(a.storage_fault && a.channel_locked);
    assert(cmd("info", "storage=error") && cmd("w", "storage error"));
    assert(cmd("ch 2", "storage invalid") && cmd("save", "storage invalid"));
    assert(cmd("unlock", "unlock yes") && a.channel_locked);
    fail_write = 1;
    assert(cmd("unlock yes", "save failed") && a.channel_locked && a.storage_fault);
    fail_write = 0;
    fail_erase_page = 1;
    assert(cmd("unlock yes", "save failed") && a.channel_locked && a.storage_fault);
    fail_erase_page = -1;
    assert(storage_start(&a, &io, 1, &store) && a.channel_locked && a.storage_fault);
    assert(cmd("unlock yes", "saved") && !a.channel_locked && !a.storage_fault);
    assert(storage_start(&a, &io, 1, &store) && !a.channel_locked && !a.storage_fault);

    test_uart();
    test_sim_noise();
    test_sim_reboot();
    test_sim_stream_rate();
    puts("all tests passed");
    return 0;
}
