/**
 * @file  config.h
 * Build-time settings. Rebuild after changing any value.
 */
#ifndef CONFIG_H
#define CONFIG_H
/* Load cell read at power-up: 1 or 2. One channel at a time. */
#ifndef LC_CHANNEL
#define LC_CHANNEL 1
#endif

/* Weighing range (e = d) and ADC defaults. */
#define CAPACITY_G        15000
#define DIVISION_G        5     /* single-interval mode */
/* Dual mode selects the division from unrounded gross weight. */
#define DUAL_INTERVAL_LIMIT_G 6000
#define DUAL_INTERVAL_LOW_G   2
#define DUAL_INTERVAL_HIGH_G  5
#define ADC_GAIN          128   /* 1, 2, 64, 128 */
#define ADC_SPS           80    /* 10 or 80 */
/* Filter: FILTER_STAGES moving averages in series, FILTER_TAPS long each */
/* No conversion for this long = ADC fault. Must exceed the ADC offset
   calibration time, about 800 ms at 10 SPS. */
#define ADC_TIMEOUT_MS    1500

#define FILTER_TAPS       3     /* 1..FILTER_MAX_TAPS */
#define FILTER_STAGES     4     /* 1..FILTER_MAX_STAGES */
#define FILTER_MAX_TAPS   32    /* sets RAM use */
#define FILTER_MAX_STAGES 4
#define STABLE_LEN        16    /* filtered outputs checked for stability */
#define ZERO_RANGE_PCT    2     /* "z" and tracking limit, +/- % of capacity */
#define STABLE_BAND_G     DIVISION_G     /* single-mode max spread in history */
/* Initial zero range is relative to calibration zero. "z" and tracking are then
   limited to ZERO_RANGE_PCT around the initial zero. */
#define INITIAL_ZERO_MIN_PCT (-5)
#define INITIAL_ZERO_MAX_PCT 15
#endif
