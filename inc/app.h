/**
 * @file  app.h
 * Application layer: owns the ADC and per-channel scale state. Only the
 * selected channel is sampled; channels are not switched automatically.
 */
#ifndef APP_H
#define APP_H
#include <stddef.h>
#include "ads1232.h"
#include "scale.h"

/** Filter presets selected by "filter n", taps x stages, fastest first. */
#define APP_PRESETS 5
extern const struct filter_preset { int taps, stages; } app_presets[APP_PRESETS];
/** Write the filter as "0(3x4)", or "custom(16x2)" if it is not a preset. */
void app_filter_name(int taps, int stages, char *out, size_t n);

typedef struct storage_io storage_io_t;   /* defined in storage.h */

typedef enum {
    INITIAL_ZERO_NONE,
    INITIAL_ZERO_PENDING,
    INITIAL_ZERO_DONE,
    INITIAL_ZERO_OUT_OF_RANGE
} initial_zero_state_t;

typedef enum {
    CLI_STREAM_OFF,
    CLI_STREAM_B,
    CLI_STREAM_W,
    CLI_STREAM_BOTH,
    CLI_STREAM_RAW          /* every conversion */
} cli_stream_mode_t;

/* Conversions waiting to be sent by "stream raw". */
#define RAW_QUEUE 8

/**
 * Application state. scale[0] is CH1 and scale[1] is CH2. Both scales share
 * the ADC gain, rate, filter shape and interval mode, but retain separate
 * calibration, zero and tare values.
 */
typedef struct {
    const ads1232_io_t *io;
    scale_t scale[2];
    const storage_io_t *store;  /* NULL = nothing is saved */
    int ch;         /* selected channel: 0 = CH1, 1 = CH2 */
    bool channel_locked;
    bool storage_fault;
    int discard;       /* conversions to discard while the ADC settles */
    int gain, sps;     /* gain: 1, 2, 64 or 128; rate: 10 or 80 SPS */
    int taps, stages;  /* filter shape, applied to both channels */
    bool adc_fault;      /* no data, or DOUT stuck low */
    bool adc_wait_low;   /* wait before retrying a persistently low DOUT */
    uint32_t last_ms;    /* last conversion or filter/recovery restart */
    bool adc_cal;   /* run ADC offset calibration on a settled sample */
    initial_zero_state_t initial_zero[2];   /* per channel */
    cli_stream_mode_t stream_mode;
    uint32_t stream_last_ms;
    /* ring of raw samples; if it fills, the oldest is dropped and the
       sample number shows the gap */
    int32_t raw_q[RAW_QUEUE];
    uint32_t raw_in, raw_out;   /* samples queued / sent */
} app_t;

/**
 * Initialize application state and start the ADC with default settings.
 * @param io board callbacks, valid for the lifetime of the application
 * @param channel initial channel, 1 or 2; invalid values fall back to 1
 */
void app_init(app_t *a, const ads1232_io_t *io, int channel);
/**
 * Select one channel and flush both filters while preserving calibration and tare.
 * Reselecting the locked channel succeeds without changing it.
 * @return false for an invalid channel or a change while locked
 */
bool app_set_channel(app_t *a, int channel);
/**
 * Set gain to 1, 2, 64 or 128; clears both calibrations and requests ADC calibration.
 * @return false if gain is unsupported
 */
bool app_set_gain(app_t *a, int gain);
/** Set both filters and clear their histories. @return false for an invalid shape. */
bool app_set_filter(app_t *a, int taps, int stages);
/** Change both channels; a changed mode clears tares and invalidates staged zeros. */
void app_set_interval(app_t *a, bool dual);
/**
 * Set 10 or 80 samples per second, flushing filters and invalidating staged zeros.
 * @return false if the rate is unsupported
 */
bool app_set_rate(app_t *a, int sps);
/** Poll at least once per conversion period; ADC I/O includes short delays. */
void app_poll(app_t *a);
#endif
