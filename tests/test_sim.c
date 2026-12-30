/* Exercise simulator-only commands through the simulated ADC. */
#define main simulator_main
#include "../tools/sim.c"
#undef main
#include <assert.h>

/** Advance the simulator by 100 polls without waiting for wall time. */
static void sim_run(app_t *a)
{
    for (int i = 0; i < 100; i++) {
        sim_ms += 12;
        app_poll(a);
    }
}

/** Erase a test page in memory without touching the user's simulator file. */
static bool memory_erase(int page)
{
    memset(flash[page], 0xff, sizeof flash[page]);
    return true;
}

/** Write a test record in memory without touching the user's simulator file. */
static bool memory_write(int page, const void *src, size_t n)
{
    memcpy(flash[page], src, n);
    return true;
}

static const storage_io_t memory_store = { f_read, memory_erase, memory_write };

/** Verify noise amplitude, invalid commands and stability-dependent operations. */
void test_sim_noise(void)
{
    app_t a;
    char out[768];
    srand(1);
    app_init(&a, &io, 1);
    assert(app_set_filter(&a, 1, 1));
    assert(command(&a, "noise off", out, sizeof out));
    sim_run(&a);
    assert(scale_stable(&a.scale[0]) && scale_counts(&a.scale[0]) == 5000);
    cli_exec(&a, "zero", out, sizeof out);
    assert(strstr(out, "ok"));
    load_g = 2000;
    sim_run(&a);
    cli_exec(&a, "cal 2000", out, sizeof out);
    assert(strstr(out, "ok cal"));

    load_g = 100;
    assert(command(&a, "noise 100", out, sizeof out));
    int32_t lo = INT32_MAX, hi = INT32_MIN;
    for (int i = 0; i < 100; i++) {
        sim_ms += 12;
        app_poll(&a);
        int32_t sample = a.scale[0].last_raw;
        if (sample < lo) lo = sample;
        if (sample > hi) hi = sample;
    }
    assert(lo >= 5000 && hi <= 71600 && hi - lo > 33300);
    assert(!scale_stable(&a.scale[0]));
    cli_exec(&a, "w", out, sizeof out);
    assert(strstr(out, "moving"));
    cli_exec(&a, "zero", out, sizeof out);
    assert(strstr(out, "err"));
    cli_exec(&a, "z", out, sizeof out);
    assert(strstr(out, "err"));
    cli_exec(&a, "t", out, sizeof out);
    assert(strstr(out, "err"));

    assert(command(&a, "noise -1", out, sizeof out) && noise_g == 100);
    assert(command(&a, "noise abc", out, sizeof out) && noise_g == 100);
    assert(command(&a, "noise 15001", out, sizeof out) && noise_g == 100);
    assert(command(&a, "noise 10 extra", out, sizeof out) && noise_g == 100);
    assert(command(&a, "noise 999999999999999999999999", out, sizeof out) && noise_g == 100);
    assert(command(&a, "noise 0", out, sizeof out));
    sim_run(&a);
    assert(scale_stable(&a.scale[0]));
    cli_exec(&a, "t", out, sizeof out);
    assert(strstr(out, "ok"));
    cli_exec(&a, "z", out, sizeof out);
    assert(strstr(out, "ok"));
    cli_exec(&a, "zero", out, sizeof out);
    assert(strstr(out, "ok"));
    assert(command(&a, "noise default", out, sizeof out) && noise_g == -1);
    sim_run(&a);
    assert(scale_counts(&a.scale[0]) >= 38200 && scale_counts(&a.scale[0]) <= 38400);
}

/** Verify firmware reboot, initial zero, load shorthand and preserved simulator state. */
void test_sim_reboot(void)
{
    app_t a;
    char out[768];
    memset(flash, 0xff, sizeof flash);
    load_g = 0;
    noise_g = 0;
    adc_state = 0;
    assert(command(&a, "reboot", out, sizeof out));
    assert(!a.scale[0].calibrated && a.initial_zero[0] == INITIAL_ZERO_NONE);
    a.store = &memory_store;
    assert(app_set_filter(&a, 1, 1));
    sim_run(&a);
    cli_exec(&a, "zero", out, sizeof out);
    assert(strstr(out, "ok"));
    assert(command(&a, "2000", out, sizeof out) && load_g == 2000);
    sim_run(&a);
    cli_exec(&a, "cal 2000", out, sizeof out);
    assert(strstr(out, "saved"));

    assert(command(&a, "load -100", out, sizeof out) && load_g == -100);
    assert(command(&a, "-100", out, sizeof out) && load_g == -100);
    assert(command(&a, " +100 ", out, sizeof out) && load_g == 100);
    assert(command(&a, "100 extra", out, sizeof out) && load_g == 100);
    assert(command(&a, "load 200 extra", out, sizeof out) && load_g == 100);
    assert(command(&a, "999999999999999999999999", out, sizeof out) && load_g == 100);
    assert(command(&a, "load", out, sizeof out) && load_g == 100);
    sim_run(&a);
    cli_exec(&a, "t 50", out, sizeof out);
    assert(strstr(out, "ok") && a.scale[0].tare_g == 50);
    assert(app_set_rate(&a, 10));         /* unsaved */
    a.stream_mode = CLI_STREAM_RAW;
    assert(command(&a, "reboot", out, sizeof out));
    assert(load_g == 100 && noise_g == 0 && a.sps == 80 &&
           a.scale[0].calibrated && !a.scale[0].tare_g &&
           a.stream_mode == CLI_STREAM_OFF && a.initial_zero[0] == INITIAL_ZERO_PENDING);
    sim_run(&a);
    assert(a.initial_zero[0] == INITIAL_ZERO_DONE && scale_gross_g(&a.scale[0]) == 0);

    assert(command(&a, "3000", out, sizeof out));
    assert(command(&a, "reboot", out, sizeof out));
    sim_run(&a);
    assert(a.initial_zero[0] == INITIAL_ZERO_OUT_OF_RANGE);
    cli_exec(&a, "w", out, sizeof out);
    assert(strstr(out, "zero error"));
    assert(command(&a, "0", out, sizeof out));
    sim_run(&a);
    assert(a.initial_zero[0] == INITIAL_ZERO_DONE);

    assert(command(&a, "noise 25", out, sizeof out));
    assert(command(&a, "adc off", out, sizeof out));
    assert(command(&a, "reboot", out, sizeof out));
    assert(noise_g == 25 && adc_state == 1 && load_g == 0);
    sim_run(&a);
    sim_run(&a);
    assert(a.adc_fault);
    assert(command(&a, "adc on", out, sizeof out));
    sim_run(&a);
    assert(!a.adc_fault);
}

/** Verify stream intervals, invalid input, tick wrap, raw streaming and reboot reset. */
void test_sim_stream_rate(void)
{
    app_t a;
    char out[768];
    memset(flash, 0xff, sizeof flash);
    adc_state = 0;
    boot(&a);
    assert(stream_interval_ms == 250);
    sim_run(&a);
    cli_exec(&a, "stream both", out, sizeof out);
    sim_ms += 249;
    assert(!cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    sim_ms++;
    assert(cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));

    assert(command(&a, "stream rate 50", out, sizeof out));
    assert(stream_interval_ms == 50 && a.stream_mode == CLI_STREAM_BOTH);
    sim_ms += 49;
    assert(!cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    sim_ms++;
    assert(cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    assert(strstr(out, "last=") && strstr(out, "not calibrated"));

    assert(command(&a, "stream rate 500", out, sizeof out));
    sim_ms += 499;
    assert(!cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    sim_ms++;
    assert(cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    uint32_t last = a.stream_last_ms;
    assert(command(&a, "stream rate 49", out, sizeof out));
    assert(command(&a, "stream rate 501", out, sizeof out));
    assert(command(&a, "stream rate -10", out, sizeof out));
    assert(command(&a, "stream rate abc", out, sizeof out));
    assert(command(&a, "stream rate 60 extra", out, sizeof out));
    assert(command(&a, "stream rate", out, sizeof out));
    assert(command(&a, "stream rate 999999999999999999999", out, sizeof out));
    assert(stream_interval_ms == 500 && a.stream_last_ms == last &&
           a.stream_mode == CLI_STREAM_BOTH);

    sim_ms = UINT32_MAX - 25u;
    assert(command(&a, "stream rate 73", out, sizeof out));
    sim_ms += 72;
    assert(!cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    sim_ms++;
    assert(cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms));
    assert(command(&a, "rate 10", out, sizeof out) && a.sps == 10);
    assert(command(&a, "rate 80", out, sizeof out) && a.sps == 80 &&
           stream_interval_ms == 73);

    cli_exec(&a, "stream raw", out, sizeof out);
    sim_run(&a);
    assert(cli_stream_poll_interval(&a, out, sizeof out, 500));
    assert(command(&a, "reboot", out, sizeof out));
    assert(stream_interval_ms == 250 && a.stream_mode == CLI_STREAM_OFF);
}
