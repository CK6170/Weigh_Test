#include <math.h>
#include <string.h>
#include "scale.h"

void scale_init(scale_t *s)
{
    memset(s, 0, sizeof *s);
    s->counts_per_g = 1000.0f;   /* placeholder until calibrated */
}

void scale_push(scale_t *s, int32_t raw)
{
    s->last_raw = raw;
    s->buf[s->head] = raw;
    s->head = (s->head + 1) % FILTER_LEN;
    if (s->n < FILTER_LEN) s->n++;
}

int32_t scale_counts(const scale_t *s)
{
    int64_t sum = 0;
    for (int i = 0; i < s->n; i++) sum += s->buf[i];
    return s->n ? (int32_t)(sum / s->n) : 0;
}

bool scale_saturated(const scale_t *s)
{
    return s->n && (s->last_raw >= 0x7FFFFF || s->last_raw <= -0x800000);
}

bool scale_stable(const scale_t *s)
{
    if (s->n < FILTER_LEN) return false;
    int32_t lo = s->buf[0], hi = s->buf[0];
    for (int i = 1; i < s->n; i++) {
        if (s->buf[i] < lo) lo = s->buf[i];
        if (s->buf[i] > hi) hi = s->buf[i];
    }
    return (float)(hi - lo) <= fabsf(s->counts_per_g) * STABLE_BAND_G;
}

int32_t scale_gross_g(const scale_t *s)
{
    float g = (float)(scale_counts(s) - s->zero_counts - s->zero_offset) / s->counts_per_g;
    return (int32_t)lroundf(g / DIVISION_G) * DIVISION_G;
}

int32_t scale_net_g(const scale_t *s) { return scale_gross_g(s) - s->tare_g; }

bool scale_overload(const scale_t *s)
{
    return scale_saturated(s) || scale_gross_g(s) > CAPACITY_G + 9 * DIVISION_G;
}

bool scale_zero(scale_t *s)
{
    if (!scale_stable(s)) return false;
    s->zero_counts = scale_counts(s);
    s->zero_offset = 0;
    s->tare_g = 0;
    s->preset_tare = false;
    return true;
}

bool scale_rezero(scale_t *s)
{
    if (!s->calibrated || !scale_stable(s) || scale_saturated(s)) return false;
    int32_t offset = scale_counts(s) - s->zero_counts;
    float g = fabsf((float)offset / s->counts_per_g);
    if (g > CAPACITY_G * ZERO_RANGE_PCT / 100.0f) return false;
    s->zero_offset = offset;
    s->tare_g = 0;
    s->preset_tare = false;
    return true;
}

bool scale_tare(scale_t *s)
{
    if (s->tare_g != 0) { s->tare_g = 0; s->preset_tare = false; return true; }
    if (!scale_stable(s) || scale_overload(s) || scale_gross_g(s) < 0) return false;
    s->tare_g = scale_gross_g(s);
    s->preset_tare = false;
    return true;
}

bool scale_preset_tare(scale_t *s, int32_t g)
{
    if (g < 0 || g > CAPACITY_G || (g && !s->calibrated)) return false;
    s->tare_g = (g + DIVISION_G / 2) / DIVISION_G * DIVISION_G;
    s->preset_tare = s->tare_g != 0;
    return true;
}

bool scale_calibrate(scale_t *s, int32_t known_g)
{
    if (known_g <= 0 || !scale_stable(s)) return false;
    if (scale_saturated(s)) return false;
    int32_t d = scale_counts(s) - s->zero_counts;
    if (d > -1000 && d < 1000) return false;     /* no real load */
    s->counts_per_g = (float)d / (float)known_g; /* sign handles reversed wiring */
    s->calibrated = true;
    s->zero_offset = 0;
    return true;
}
