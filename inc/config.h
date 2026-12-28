/**
 * @file  config.h
 * Build-time settings. Rebuild after changing any value.
 */
#ifndef CONFIG_H
#define CONFIG_H
/* Which load cells are read. Change LC_MODE to select. */
/* Channel modes. Single-channel modes never switch the ADC input. */
#define LC_CH1_ONLY 1
#define LC_CH2_ONLY 2
#define LC_BOTH     3
#ifndef LC_MODE
#define LC_MODE LC_CH1_ONLY
#endif

/* Assumed values: adjust to your load cell */
/* Weighing range (e = d) and ADC defaults. */
#define CAPACITY_G        15000
#define DIVISION_G        5
#define ADC_GAIN          128   /* 1, 2, 64, 128 */
#define ADC_SPS           80    /* 10 or 80 */
/* Filter: FILTER_STAGES moving averages in series, FILTER_TAPS long each */
#define FILTER_TAPS       8     /* 1..FILTER_MAX_TAPS */
#define FILTER_STAGES     4     /* 1..FILTER_MAX_STAGES */
#define FILTER_MAX_TAPS   32    /* sets RAM use */
#define FILTER_MAX_STAGES 4
#define STABLE_LEN        16    /* filtered outputs checked for stability */
#define ZERO_RANGE_PCT    2     /* "z" limit: +/- % of capacity from calibration zero */
#define STABLE_BAND_G     DIVISION_G     /* max spread inside the filter window */
#define SETTLE_DISCARD    1     /* samples dropped after a channel switch */
#define MODBUS_ADDR       1
#endif
