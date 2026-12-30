/**
 * @file  ads1232.c
 * ADS1232 driver. A conversion is ready when DRDY/DOUT goes low; 24 SCLK
 * pulses then shift it out, MSB first. See the TI ADS123x datasheet.
 */
#include "ads1232.h"

/**
 * Issue one SCLK pulse.
 * @return DOUT level sampled while SCLK is high.
 */
static int pulse(const ads1232_io_t *io)
{
    io->sclk(1);
    io->delay_us(1);
    int bit = io->dout();
    io->sclk(0);
    io->delay_us(1);
    return bit;
}

/**
 * Start or reset the ADC with the PDWN pulse sequence. The application also
 * calls this during fault recovery.
 * @param io board access functions
 */
void ads1232_power_up(const ads1232_io_t *io)
{
    /* Datasheet power-up sequence on PDWN */
    io->sclk(0);
    io->pdwn(0); io->delay_us(20);
    io->pdwn(1); io->delay_us(30);
    io->pdwn(0); io->delay_us(30);
    io->pdwn(1);
}

/** @return true when a conversion is waiting (DOUT low); does not block. */
bool ads1232_ready(const ads1232_io_t *io) { return io->dout() == 0; }

/**
 * Select the input channel.
 * @param channel 0 = AIN1, 1 = AIN2
 */
void ads1232_select(const ads1232_io_t *io, int channel) { io->a0(channel); }

/**
 * Clock in the 24 data bits and convert them to a signed value.
 * @return -8388608 .. 8388607
 */
static int32_t shift_in(const ads1232_io_t *io)
{
    uint32_t v = 0;
    for (int i = 0; i < 24; i++)
        v = (v << 1) | (uint32_t)(pulse(io) & 1);
    /* sign-extend 24-bit two's complement */
    return (int32_t)(v ^ 0x800000u) - 0x800000;
}

/**
 * Read one conversion. Call only when ads1232_ready() is true.
 * @return signed 24-bit result
 */
int32_t ads1232_read(const ads1232_io_t *io)
{
    int32_t v = shift_in(io);
    pulse(io);              /* 25th clock forces DOUT high */
    return v;
}

/**
 * Read one conversion, then start the ADC's internal offset calibration
 * (26 clocks in total). DOUT stays high until calibration has finished.
 * @return the conversion read before calibrating
 */
int32_t ads1232_read_and_calibrate(const ads1232_io_t *io)
{
    int32_t v = shift_in(io);
    pulse(io);
    pulse(io);
    return v;
}
