/**
 * @file  scale.c
 * Weight calculation:
 *   gross = (filtered counts - zero_counts - zero_offset) / counts_per_g
 *   net   = gross - tare
 * gross is rounded to DIVISION_G.
 */
#include <math.h>
#include <string.h>
#include "scale.h"

/* Clear all state. The scale is uncalibrated afterwards. */
void scale_init(scale_t *s)
{
    memset(s, 0, sizeof *s);
    /* Also sets the stability band until the scale is calibrated. */
    s->counts_per_g = 1000.0f;   /* placeholder until calibrated */
}

/**
 * Add one ADC sample to the filter.
 * @param raw signed ADC counts
 */
void scale_push(scale_t *s, int32_t raw)
{
    s->last_raw = raw;
    s->buf[s->head] = raw;
    s->head = (s->head + 1) % FILTER_LEN;
    if (s->n < FILTER_LEN) s->n++;
}

/* @return moving average of the stored samples, 0 if there are none. */
int32_t scale_counts(const scale_t *s)
{
    /* 64-bit sum, so that adding many 24-bit samples cannot overflow. */
    int64_t sum = 0;
    for (int i = 0; i < s->n; i++) sum += s->buf[i];
    return s->n ? (int32_t)(sum / s->n) : 0;
}

/* @return true if the latest sample is at an ADC full-scale limit. */
bool scale_saturated(const scale_t *s)
{
    return s->n && (s->last_raw >= 0x7FFFFF || s->last_raw <= -0x800000);
}

/**
 * @return true if the filter is full and the spread of its samples is
 *         within STABLE_BAND_G.
 */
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

/* @return weight above zero, rounded to the division. */
int32_t scale_gross_g(const scale_t *s)
{
    float g = (float)(scale_counts(s) - s->zero_counts - s->zero_offset) / s->counts_per_g;
    return (int32_t)lroundf(g / DIVISION_G) * DIVISION_G;
}

/* @return gross weight minus tare. */
int32_t scale_net_g(const scale_t *s) { return scale_gross_g(s) - s->tare_g; }

/* @return true above capacity + 9 divisions, or if the ADC is saturated. */
bool scale_overload(const scale_t *s)
{
    return scale_saturated(s) || scale_gross_g(s) > CAPACITY_G + 9 * DIVISION_G;
}

/**
 * Calibration zero: record the empty platform. First step of calibration.
 * Also clears the operating zero and the tare.
 * @return false if the reading is not stable
 */
bool scale_zero(scale_t *s)
{
    if (!scale_stable(s)) return false;
    s->zero_counts = scale_counts(s);
    s->zero_offset = 0;
    s->tare_g = 0;
    s->preset_tare = false;
    return true;
}

/**
 * Operating zero (the "z" command). Does not change the calibration.
 * Clears the tare.
 * @return false if uncalibrated, unstable, saturated, or further than
 *         ZERO_RANGE_PCT of capacity from the calibration zero
 */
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

/**
 * Toggle tare. An active tare is cleared; otherwise the present gross
 * weight becomes the tare.
 * @return false if a new tare is refused (unstable, overload or negative)
 */
bool scale_tare(scale_t *s)
{
    if (s->tare_g != 0) { s->tare_g = 0; s->preset_tare = false; return true; }
    if (!scale_stable(s) || scale_overload(s) || scale_gross_g(s) < 0) return false;
    s->tare_g = scale_gross_g(s);
    s->preset_tare = false;
    return true;
}

/**
 * Set a tare from a known value, rounded to the nearest division.
 * @param g tare in grams, 0 clears
 * @return false if out of range or the scale is uncalibrated
 */
bool scale_preset_tare(scale_t *s, int32_t g)
{
    if (g < 0 || g > CAPACITY_G || (g && !s->calibrated)) return false;
    s->tare_g = (g + DIVISION_G / 2) / DIVISION_G * DIVISION_G;
    s->preset_tare = s->tare_g != 0;
    return true;
}

/**
 * Span calibration with a known weight on the platform. Call scale_zero()
 * on the empty platform first.
 * @param known_g weight on the platform in grams
 * @return false if unstable, saturated, or the load changed the reading
 *         by less than 1000 counts
 */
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
