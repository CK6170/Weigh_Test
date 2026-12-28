#include "ads1232.h"

static int pulse(const ads1232_io_t *io)
{
    io->sclk(1);
    io->delay_us(1);
    int bit = io->dout();
    io->sclk(0);
    io->delay_us(1);
    return bit;
}

void ads1232_power_up(const ads1232_io_t *io)
{
    /* Datasheet power-up sequence on PDWN */
    io->sclk(0);
    io->pdwn(0); io->delay_us(20);
    io->pdwn(1); io->delay_us(30);
    io->pdwn(0); io->delay_us(30);
    io->pdwn(1);
}

bool ads1232_ready(const ads1232_io_t *io) { return io->dout() == 0; }

void ads1232_select(const ads1232_io_t *io, int channel) { io->a0(channel); }

static int32_t shift_in(const ads1232_io_t *io)
{
    uint32_t v = 0;
    for (int i = 0; i < 24; i++)
        v = (v << 1) | (uint32_t)(pulse(io) & 1);
    /* sign-extend 24-bit two's complement */
    return (int32_t)(v ^ 0x800000u) - 0x800000;
}

int32_t ads1232_read(const ads1232_io_t *io)
{
    int32_t v = shift_in(io);
    pulse(io);              /* 25th clock forces DOUT high */
    return v;
}

int32_t ads1232_read_and_calibrate(const ads1232_io_t *io)
{
    int32_t v = shift_in(io);
    pulse(io);
    pulse(io);
    return v;
}
