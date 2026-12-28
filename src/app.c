#include "app.h"

static void start_channel(app_t *a, int ch)
{
    a->ch = ch;
    a->discard = SETTLE_DISCARD;
    ads1232_select(a->io, ch);
}

bool app_channel_enabled(const app_t *a, int ch)
{
    return a->mode == LC_BOTH || a->mode == ch + 1;
}

bool app_set_mode(app_t *a, int mode)
{
    if (mode < LC_CH1_ONLY || mode > LC_BOTH) return false;
    a->mode = mode;
    for (int i = 0; i < 2; i++) { a->scale[i].n = 0; a->scale[i].head = 0; }
    start_channel(a, mode == LC_CH2_ONLY ? 1 : 0);
    return true;
}

static void restart_filter(app_t *a)
{
    for (int i = 0; i < 2; i++) { a->scale[i].n = 0; a->scale[i].head = 0; }
    a->discard = 4;          /* let the digital filter settle */
}

bool app_set_gain(app_t *a, int gain)
{
    int code = gain == 1 ? 0 : gain == 2 ? 1 : gain == 64 ? 2 : gain == 128 ? 3 : -1;
    if (code < 0) return false;
    a->io->gain(code >> 1, code & 1);
    a->gain = gain;
    scale_init(&a->scale[0]);    /* old calibration is wrong at a new gain */
    scale_init(&a->scale[1]);
    restart_filter(a);
    a->adc_cal = true;
    return true;
}

bool app_set_rate(app_t *a, int sps)
{
    if (sps != 10 && sps != 80) return false;
    a->io->speed(sps == 80);
    a->sps = sps;
    restart_filter(a);
    return true;
}

void app_init(app_t *a, const ads1232_io_t *io, int mode)
{
    a->io = io;
    scale_init(&a->scale[0]);
    scale_init(&a->scale[1]);
    ads1232_power_up(io);
    if (!app_set_mode(a, mode)) app_set_mode(a, LC_CH1_ONLY);
    app_set_rate(a, ADC_SPS);
    app_set_gain(a, ADC_GAIN);
}

void app_poll(app_t *a)
{
    if (!ads1232_ready(a->io)) return;
    if (a->discard == 0 && a->adc_cal) {
        ads1232_read_and_calibrate(a->io);
        a->adc_cal = false;
        return;
    }
    int32_t raw = ads1232_read(a->io);
    if (a->discard > 0) { a->discard--; return; }
    scale_push(&a->scale[a->ch], raw);
    if (a->mode == LC_BOTH)          /* alternate; single mode never switches */
        start_channel(a, !a->ch);
}
