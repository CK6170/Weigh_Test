/**
 * @file  scale.c
 * Weight calculation:
 *   gross = (filtered counts - zero_counts - zero_offset) * span
 *   net   = gross - tare
 * The display division depends on the selected interval mode.
 */
#include <math.h>
#include <string.h>
#include "scale.h"

_Static_assert(FILTER_MAX_TAPS <= 255, "32-bit filter sum would overflow");

/** @return log2(taps) if taps is a supported power of two, otherwise -1. */
static int shift_for(int taps)
{
    for (int k = 0; k < 8; k++)
        if (taps == 1 << k) return k;
    return -1;
}

/** Discard fractional tracking credit and the previous tracking direction. */
static void reset_tracking(scale_t *s)
{
    s->track_credit = 0.0f;
    s->track_direction = 0;
}

/** Clear all state and install the default filter; the scale is uncalibrated. */
void scale_init(scale_t *s)
{
    memset(s, 0, sizeof *s);
    /* Also sets the stability band until the scale is calibrated. */
    s->taps = FILTER_TAPS;
    s->shift = shift_for(FILTER_TAPS);
    s->stages = FILTER_STAGES;
    s->span = 1.0f / 1000.0f;   /* placeholder until calibrated */
    s->inv_span = 1.0f / s->span;
}

/** Clear filter history and tracking credit without clearing calibration or tare. */
void scale_flush(scale_t *s)
{
    memset(s->stage, 0, sizeof s->stage);
    s->n = s->hist_n = s->hist_head = 0;
    reset_tracking(s);
}

/**
 * Change the moving-average cascade and discard its previous samples.
 * @param taps samples per stage, from 1 to FILTER_MAX_TAPS
 * @param stages number of stages, from 1 to FILTER_MAX_STAGES
 * @return false without changing the filter if either value is out of range
 */
bool scale_set_filter(scale_t *s, int taps, int stages)
{
    if (taps < 1 || taps > FILTER_MAX_TAPS || stages < 1 || stages > FILTER_MAX_STAGES)
        return false;
    s->taps = taps;
    s->shift = shift_for(taps);
    s->stages = stages;
    scale_flush(s);
    return true;
}

/**
 * Select single or dual interval. A change clears tare and tracking credit
 * and invalidates a staged calibration zero; selecting the current mode does nothing.
 * @param dual true for dual interval
 */
void scale_set_interval(scale_t *s, bool dual)
{
    if (s->dual_interval == dual) return;
    s->dual_interval = dual;
    s->tare_g = 0;
    s->preset_tare = false;
    scale_invalidate_calibration_zero(s);
    reset_tracking(s);
}

/** Convert counts relative to calibration and operating zero to unrounded grams. */
static float gross_from_counts(const scale_t *s, int32_t counts)
{
    return (float)(counts - s->zero_counts - s->zero_offset) * s->span;
}

/**
 * Select the division from gross counts, resolving the dual boundary to the
 * nearest ADC count. Before calibration, dual mode uses the low division.
 * @return division in grams
 */
static int division_for_counts(const scale_t *s, int32_t counts)
{
    if (!s->dual_interval) return DIVISION_G;
    float delta = (float)(counts - s->zero_counts - s->zero_offset);
    if (s->span < 0) delta = -delta;
    /* A threshold between ADC counts is resolved to the nearest count. */
    if (!s->calibrated || delta <= DUAL_INTERVAL_LIMIT_G * fabsf(s->inv_span) + 0.5f)
        return DUAL_INTERVAL_LOW_G;
    return DUAL_INTERVAL_HIGH_G;
}

/** @return the division in grams for the latest filtered reading. */
int scale_division_g(const scale_t *s)
{
    return division_for_counts(s, scale_counts(s));
}

/**
 * Add one ADC sample to the filter. Each stage is a moving average that
 * feeds the next one. A stage passes nothing on until it is full, so the
 * first output appears after stages * (taps - 1) + 1 samples.
 * The cascade is a symmetric FIR: delay = stages * (taps - 1) / 2 samples.
 * @param raw signed ADC counts
 */
void scale_push(scale_t *s, int32_t raw)
{
    s->last_raw = raw;
    if (s->n < 30000) s->n++;
    int32_t v = raw;
    for (int k = 0; k < s->stages; k++) {
        /* running sum: add the newest sample, drop the oldest */
        if (s->stage[k].n == s->taps) s->stage[k].sum -= s->stage[k].buf[s->stage[k].head];
        else s->stage[k].n++;
        s->stage[k].buf[s->stage[k].head] = v;
        s->stage[k].sum += v;
        s->stage[k].head = (s->stage[k].head + 1) % s->taps;
        if (s->stage[k].n < s->taps) return;
        /* Power of two: add half and shift (rounds to nearest; GCC shifts
           negative values arithmetically). Otherwise hardware divide. */
        if (s->shift >= 0)
            v = (s->stage[k].sum + (s->taps >> 1)) >> s->shift;
        else
            v = s->stage[k].sum / s->taps;
    }
    s->hist[s->hist_head] = v;
    s->hist_head = (s->hist_head + 1) % STABLE_LEN;
    if (s->hist_n < STABLE_LEN) s->hist_n++;
}

/** @return latest filter output, or 0 while the filter is still filling. */
int32_t scale_counts(const scale_t *s)
{
    return s->hist_n ? s->hist[(s->hist_head + STABLE_LEN - 1) % STABLE_LEN] : 0;
}

/** @return true if the latest raw sample is at an ADC full-scale limit. */
bool scale_saturated(const scale_t *s)
{
    return s->n && (s->last_raw >= 0x7FFFFF || s->last_raw <= -0x800000);
}

/**
 * @return true if the last STABLE_LEN filter outputs are within
 *         the applicable stability band of each other.
 */
bool scale_stable(const scale_t *s)
{
    if (s->hist_n < STABLE_LEN) return false;
    int32_t lo = s->hist[0], hi = s->hist[0];
    for (int i = 1; i < STABLE_LEN; i++) {
        if (s->hist[i] < lo) lo = s->hist[i];
        if (s->hist[i] > hi) hi = s->hist[i];
    }
    /* A window crossing the boundary uses the finer stability band. */
    int band = s->dual_interval ?
        division_for_counts(s, s->span < 0 ? hi : lo) : STABLE_BAND_G;
    return (float)(hi - lo) * fabsf(s->span) <= band;
}

/**
 * Check the unrounded gross reading against one quarter of the active division.
 * @return true only when calibrated, stable, unsaturated and within the band
 */
bool scale_center_zero(const scale_t *s)
{
    if (!s->calibrated || !scale_stable(s) || scale_saturated(s)) return false;
    float counts = (float)(scale_counts(s) - s->zero_counts - s->zero_offset);
    return fabsf(counts) * fabsf(s->span) <= scale_division_g(s) / 4.0f;
}

/** @return gross grams rounded to the active division. */
int32_t scale_gross_g(const scale_t *s)
{
    float g = gross_from_counts(s, scale_counts(s));
    int division = scale_division_g(s);
    return (int32_t)lroundf(g / division) * division;
}

/** @return indicated gross minus tare in grams, rounded again in dual mode. */
int32_t scale_net_g(const scale_t *s)
{
    if (!s->dual_interval) return scale_gross_g(s) - s->tare_g;
    /* Re-round after subtraction: a tare set in the fine range may not be a
       multiple of the coarse division. Indicated gross keeps net at zero after tare. */
    int division = scale_division_g(s);
    float net = (float)(scale_gross_g(s) - s->tare_g);
    return (int32_t)lroundf(net / division) * division;
}

/** @return true when indicated gross exceeds capacity plus nine divisions. */
bool scale_overload(const scale_t *s)
{
    return scale_gross_g(s) > CAPACITY_G + 9 * scale_division_g(s);
}

/**
 * Stage the empty-platform reading without changing the active calibration.
 * A failed attempt invalidates a previously staged zero.
 * @return false if the reading is unstable or saturated
 */
bool scale_zero(scale_t *s)
{
    if (s->calibration_pending) s->calibration_zero_valid = false;
    if (!scale_stable(s) || scale_saturated(s)) return false;
    reset_tracking(s);
    s->calibration_zero = scale_counts(s);
    s->calibration_pending = true;
    s->calibration_zero_valid = true;
    return true;
}

/** Discard a staged calibration zero without changing the active calibration. */
void scale_cancel_calibration(scale_t *s)
{
    s->calibration_pending = false;
    s->calibration_zero_valid = false;
    reset_tracking(s);
}

/** Require a new zero if a calibration is currently staged. */
void scale_invalidate_calibration_zero(scale_t *s)
{
    if (s->calibration_pending) s->calibration_zero_valid = false;
}

/**
 * Operating zero (the "z" command). Does not change the calibration.
 * Clears the tare.
 * @return false if uncalibrated, unstable, saturated, or further than
 *         ZERO_RANGE_PCT of capacity from the initial zero (the calibration
 *         zero if there was no initial zero)
 */
bool scale_rezero(scale_t *s)
{
    if (!s->calibrated || !scale_stable(s) || scale_saturated(s)) return false;
    int32_t offset = scale_counts(s) - s->zero_counts;
    float limit = CAPACITY_G * ZERO_RANGE_PCT / 100.0f * fabsf(s->inv_span);
    if (fabsf((float)(offset - s->zero_ref)) > limit + 0.5f) return false;
    reset_tracking(s);
    s->zero_offset = offset;
    s->tare_g = 0;
    s->preset_tare = false;
    return true;
}

/**
 * Set startup zero and the operating-zero range reference from the current
 * stable reading, relative to calibration zero.
 * @return false if uncalibrated, unstable, saturated or outside the startup range
 */
bool scale_initial_zero(scale_t *s)
{
    if (!s->calibrated || !scale_stable(s) || scale_saturated(s)) return false;
    int32_t offset = scale_counts(s) - s->zero_counts;
    float counts = s->span < 0 ? -(float)offset : (float)offset;
    float k = fabsf(s->inv_span);
    if (counts < CAPACITY_G * INITIAL_ZERO_MIN_PCT / 100.0f * k - 0.5f ||
        counts > CAPACITY_G * INITIAL_ZERO_MAX_PCT / 100.0f * k + 0.5f) return false;
    reset_tracking(s);
    s->zero_offset = offset;
    s->zero_ref = offset;
    return true;
}

/**
 * Track a stable, untared reading within half a division of operating zero.
 * Movement is limited to half a division per second and the configured range
 * around the initial-zero reference. Ineligible readings reset tracking credit.
 * @param now_ms current wrapping millisecond counter
 */
void scale_track_zero(scale_t *s, uint32_t now_ms)
{
    int32_t offset = scale_counts(s) - s->zero_counts;
    int32_t error = offset - s->zero_offset;
    float k = fabsf(s->inv_span);
    float limit = roundf(k * CAPACITY_G * ZERO_RANGE_PCT / 100.0f);
    if (!s->calibrated || s->tare_g || !scale_stable(s) || scale_saturated(s) ||
        fabsf((float)error) * fabsf(s->span) > scale_division_g(s) / 2.0f ||
        fabsf((float)(s->zero_offset - s->zero_ref)) > limit || !error) {
        reset_tracking(s);
        return;
    }

    int direction = error > 0 ? 1 : -1;
    if (s->track_direction != direction || now_ms - s->track_ms > ADC_TIMEOUT_MS) {
        reset_tracking(s);
        s->track_direction = direction;
        s->track_ms = now_ms;
        return;
    }

    uint32_t elapsed = now_ms - s->track_ms;
    s->track_ms = now_ms;
    /* Accumulate at most half a division per second, including fractional counts. */
    s->track_credit += k * ((float)elapsed * scale_division_g(s) / 2000.0f);
    float remaining = fabsf((float)error);
    float bound = limit - (float)direction * (float)(s->zero_offset - s->zero_ref);
    float allowed = fminf(s->track_credit, fminf(remaining, bound));
    /* Permit one float ULP at an integral count, without crossing either bound. */
    int32_t step = (int32_t)fminf(nextafterf(allowed, INFINITY), fminf(remaining, bound));
    s->zero_offset += direction * step;
    s->track_credit = fmaxf(0.0f, s->track_credit - (float)step);
    if (step == (int32_t)remaining || bound < 1.0f) reset_tracking(s);
}

/**
 * Toggle tare. An active tare is cleared; otherwise the present gross
 * weight becomes the tare.
 * @return false if a new tare is refused (unstable, saturated, overload or negative)
 */
bool scale_tare(scale_t *s)
{
    if (s->tare_g != 0) { reset_tracking(s); s->tare_g = 0; s->preset_tare = false; return true; }
    if (!scale_stable(s) || scale_saturated(s) || scale_overload(s) || scale_gross_g(s) < 0)
        return false;
    reset_tracking(s);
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
    reset_tracking(s);
    int division = scale_division_g(s);
    s->tare_g = (g + division / 2) / division * division;
    s->preset_tare = s->tare_g != 0;
    return true;
}

/**
 * Prepare a signed grams-per-count span without changing the active calibration.
 * @param known_g positive calibration mass in grams
 * @param cal receives the staged zero and proposed span; use only on success
 * @return false if zero is not staged and valid, the reading is unstable or
 *         saturated, the count change is too small, or the span is invalid
 */
bool scale_prepare_calibration(const scale_t *s, int32_t known_g,
                               scale_calibration_t *cal)
{
    if (!s->calibration_pending || !s->calibration_zero_valid ||
        known_g <= 0 || !scale_stable(s)) return false;
    if (scale_saturated(s)) return false;
    int32_t d = scale_counts(s) - s->calibration_zero;
    if (d > -1000 && d < 1000) return false;     /* no real load */
    cal->zero_counts = s->calibration_zero;
    cal->span = (float)known_g / (float)d;
    return scale_span_valid(cal->span);
}

/**
 * Check that a signed span and its reciprocal are finite and nonzero and
 * that its magnitude is within the calibration and 24-bit ADC limits.
 * @param span signed grams per count
 * @return true if the span can be accepted
 */
bool scale_span_valid(float span)
{
    if (!isfinite(span) || span == 0.0f) return false;
    /* A calibration uses at least 1000 counts, at most capacity grams, and
       the difference of two signed 24-bit ADC readings. */
    float magnitude = fabsf(span);
    if (magnitude < 1.0f / 0xFFFFFF || magnitude > (float)CAPACITY_G / 1000.0f)
        return false;
    float inverse = 1.0f / span;
    return isfinite(inverse) && inverse != 0.0f;
}

/**
 * Activate a validated calibration, cache its reciprocal, and clear the
 * operating zero, initial-zero reference, tare and pending calibration.
 * @param cal previously prepared or validated calibration
 */
void scale_apply_calibration(scale_t *s, const scale_calibration_t *cal)
{
    reset_tracking(s);
    s->zero_counts = cal->zero_counts;
    s->span = cal->span;
    s->inv_span = 1.0f / cal->span;
    s->calibrated = true;
    s->zero_offset = 0;
    s->zero_ref = 0;
    s->tare_g = 0;
    s->preset_tare = false;
    s->calibration_pending = false;
    s->calibration_zero_valid = false;
}
