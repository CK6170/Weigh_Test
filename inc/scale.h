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

void    scale_init(scale_t *s);
void    scale_push(scale_t *s, int32_t raw);
/** Empty the filter. Calibration and tare are kept. */
void    scale_flush(scale_t *s);
/** Change the filter shape and flush. @return false if out of range. */
bool    scale_set_filter(scale_t *s, int taps, int stages);
/** If the mode changes, clear tare and invalidate any staged calibration zero. */
void    scale_set_interval(scale_t *s, bool dual);
/** In dual mode select by unrounded gross, using the low range until calibrated. */
int     scale_division_g(const scale_t *s);
int32_t scale_counts(const scale_t *s);              /* filtered */
bool    scale_saturated(const scale_t *s);           /* latest raw sample at ADC limit */
bool    scale_stable(const scale_t *s);
bool    scale_center_zero(const scale_t *s);
bool    scale_overload(const scale_t *s);
/** Rounded gross and net indications; dual-mode net is rounded again after tare. */
int32_t scale_gross_g(const scale_t *s);
int32_t scale_net_g(const scale_t *s);
bool    scale_zero(scale_t *s);                      /* stages calibration zero */
void    scale_cancel_calibration(scale_t *s);
void    scale_invalidate_calibration_zero(scale_t *s);
bool    scale_rezero(scale_t *s);                    /* operating zero */
bool    scale_initial_zero(scale_t *s);              /* startup range */
void    scale_track_zero(scale_t *s, uint32_t now_ms);
bool    scale_tare(scale_t *s);                      /* toggles: clears an active tare */
bool    scale_preset_tare(scale_t *s, int32_t g);    /* 0 clears */
/** Prepare without modifying active calibration; the caller can persist it first. */
bool    scale_prepare_calibration(const scale_t *s, int32_t known_g,
                                  scale_calibration_t *cal);
/** True if span is finite and within the physically calibratable range. */
bool    scale_span_valid(float span);
/** Activate a prepared calibration and clear operating zero and tare. */
void    scale_apply_calibration(scale_t *s, const scale_calibration_t *cal);
#endif
