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

/**
 * State of one weighing channel. Held in RAM only: calibration, zero and
 * tare are lost at power-off.
 * buf, n, head : moving-average ring buffer, its fill level and write index
 */
typedef struct {
    int32_t buf[FILTER_LEN];
    int     n, head;
    int32_t zero_counts;     /* empty platform */
    float   counts_per_g;    /* from span calibration */
    int32_t zero_offset;     /* operating zero, relative to zero_counts */
    int32_t tare_g;
    bool    preset_tare;     /* tare was typed in, not weighed */
    int32_t last_raw;        /* latest unfiltered sample */
    bool    calibrated;
} scale_t;

void    scale_init(scale_t *s);
void    scale_push(scale_t *s, int32_t raw);
int32_t scale_counts(const scale_t *s);              /* filtered */
bool    scale_saturated(const scale_t *s);             /* ADC input out of range */
bool    scale_stable(const scale_t *s);
bool    scale_overload(const scale_t *s);
int32_t scale_gross_g(const scale_t *s);
int32_t scale_net_g(const scale_t *s);
bool    scale_zero(scale_t *s);                      /* needs stable */
bool    scale_rezero(scale_t *s);                    /* operating zero */
bool    scale_tare(scale_t *s);                      /* toggles: clears an active tare */
bool    scale_preset_tare(scale_t *s, int32_t g);    /* 0 clears */
bool    scale_calibrate(scale_t *s, int32_t known_g);/* needs stable */
#endif
