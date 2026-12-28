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

void app_init(app_t *a, const ads1232_io_t *io, int mode)
{
    a->io = io;
    scale_init(&a->scale[0]);
    scale_init(&a->scale[1]);
    ads1232_power_up(io);
    if (!app_set_mode(a, mode)) app_set_mode(a, LC_CH1_ONLY);
}

void app_poll(app_t *a)
{
    if (!ads1232_ready(a->io)) return;
    int32_t raw = ads1232_read(a->io);
    if (a->discard > 0) { a->discard--; return; }
    scale_push(&a->scale[a->ch], raw);
    if (a->mode == LC_BOTH)          /* alternate; single mode never switches */
        start_channel(a, !a->ch);
}
