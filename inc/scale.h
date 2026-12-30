/**
 * @file  scale.h
 * Weighing logic for one load cell: filter, stability, zero, tare and span
 * calibration. Pure C with no hardware access. Weights are in grams.
 */
#ifndef SCALE_H
#define SCALE_H
#include <stdbool.h>
#include <stdint.h>
#include "config.h"

typedef struct {
    int32_t zero_counts;
    float span;               /* signed grams per ADC count */
} scale_calibration_t;

/**
 * State of one weighing channel. Operating zero and tare are held in RAM.
 * The storage module can save and restore calibration.
 *   taps, stages : filter shape
 * stage        : one moving average per stage (ring buffer and running sum)
 * n            : samples received since the last flush (saturates)
 * hist         : latest filter outputs, used for the stability check
 */
typedef struct {
    int     taps, stages;
    int     shift;           /* log2(taps), or -1 if not a power of two */
    struct {
        int32_t buf[FILTER_MAX_TAPS];
        int32_t sum;         /* 24-bit samples: fits up to 255 taps */
        int     n, head;
    } stage[FILTER_MAX_STAGES];
    int     n;
    int32_t hist[STABLE_LEN];
    int     hist_n, hist_head;
    int32_t zero_counts;     /* empty platform */
    float   span;            /* signed grams per count; negative for reversed wiring */
    float   inv_span;        /* derived counts per gram for count-domain limits */
    int32_t zero_offset;     /* operating zero, relative to zero_counts */
    int32_t tare_g;
    int32_t zero_ref;        /* initial zero, relative to zero_counts; the
                                "z" and tracking range is centred on it */
    bool    preset_tare;     /* tare was typed in, not weighed */
    bool    dual_interval;
    int32_t last_raw;        /* latest unfiltered sample */
    bool    calibrated;
    bool    calibration_pending;
    bool    calibration_zero_valid; /* a pending zero must be restaged if false */
    int32_t calibration_zero;        /* staged zero; not active until calibration */
    uint32_t track_ms;
    float   track_credit;
    int     track_direction;
} scale_t;

/** Clear state and install the default filter; the scale is uncalibrated. */
void    scale_init(scale_t *s);
/** Push one signed ADC count through the filter and update stability history. */
void    scale_push(scale_t *s, int32_t raw);
/** Empty the filter. Calibration and tare are kept. */
void    scale_flush(scale_t *s);
/** Change the filter shape and flush. @return false if out of range. */
bool    scale_set_filter(scale_t *s, int taps, int stages);
/** If the mode changes, clear tare and invalidate any staged calibration zero. */
void    scale_set_interval(scale_t *s, bool dual);
/** In dual mode select by unrounded gross, using the low range until calibrated. */
int     scale_division_g(const scale_t *s);
/** @return latest filtered counts, or zero before the first filter output. */
int32_t scale_counts(const scale_t *s);
/** @return true if the latest raw sample is at an ADC limit. */
bool    scale_saturated(const scale_t *s);
/** @return true if a full history is within the applicable stability band. */
bool    scale_stable(const scale_t *s);
/** @return true if calibrated, stable, unsaturated and within 0.25 division of zero. */
bool    scale_center_zero(const scale_t *s);
/** @return true if indicated gross exceeds capacity plus nine divisions. */
bool    scale_overload(const scale_t *s);
/** @return gross grams rounded to the active division. */
int32_t scale_gross_g(const scale_t *s);
/** @return gross minus tare in grams; dual-mode net is rounded again. */
int32_t scale_net_g(const scale_t *s);
/**
 * Stage a stable, unsaturated calibration zero without changing active calibration.
 * A failure invalidates any previously staged zero.
 * @return true if the zero was staged
 */
bool    scale_zero(scale_t *s);
/** Discard a staged zero without changing active calibration. */
void    scale_cancel_calibration(scale_t *s);
/** Require a new zero if calibration is pending. */
void    scale_invalidate_calibration_zero(scale_t *s);
/**
 * Set operating zero relative to initial zero, or calibration zero if none.
 * On success clear tare; reject uncalibrated, unstable, saturated or out-of-range readings.
 * @return true if operating zero was set
 */
bool    scale_rezero(scale_t *s);
/**
 * Set initial zero and the operating range reference relative to calibration zero.
 * @return false if uncalibrated, unstable, saturated or outside the startup range
 */
bool    scale_initial_zero(scale_t *s);
/**
 * Track stable, untared readings within half a division of zero at a maximum
 * rate of half a division per second, within the configured zero range.
 * @param now_ms current wrapping millisecond counter
 */
void    scale_track_zero(scale_t *s, uint32_t now_ms);
/**
 * Clear an active tare, or set tare to the current indicated gross weight.
 * @return false if a new tare is unstable, saturated, overloaded or negative
 */
bool    scale_tare(scale_t *s);
/**
 * Set a preset tare rounded to the active division.
 * @param g tare in grams; zero clears it
 * @return false if out of range or nonzero while uncalibrated
 */
bool    scale_preset_tare(scale_t *s, int32_t g);
/**
 * Prepare a signed span without changing active calibration; it may be saved
 * before activation. A valid staged zero and stable, unsaturated load are required.
 * @param known_g positive calibration mass in grams
 * @param cal candidate output, valid only if this function succeeds
 * @return true if the count change and resulting span are valid
 */
bool    scale_prepare_calibration(const scale_t *s, int32_t known_g,
                                  scale_calibration_t *cal);
/** True if span is finite and within the physically calibratable range. */
bool    scale_span_valid(float span);
/** Activate a validated calibration, clearing operating zero, tare and staging. */
void    scale_apply_calibration(scale_t *s, const scale_calibration_t *cal);
#endif
