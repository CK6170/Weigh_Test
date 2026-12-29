/**
 * @file  sim.c
 * PC simulator: the real application and commands with a fake ADS1232.
 * Extra commands: load <grams>, exit (or quit, q, Ctrl+D).
 */
/* PC simulator: the real app and commands with a fake ADS1232.
   Extra commands: load <grams>, exit (or quit, q, Ctrl+D) */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cli.h"
#include "storage.h"

/* Simulated platform load and ADC serial state. */
static int load_g, gain_now = 128, sel, clk, pulses, fresh, out_bit;
static uint32_t word, sim_ms;
static int busy, adc_state;   /* 0 = working, 1 = silent, 2 = DOUT stuck low */

/**
 * Fake SCLK. On each rising edge, present the next data bit. A new value is
 * made at the first bit: offset + load * sensitivity + noise, clipped to
 * 24 bits. CH2 is negated.
 */
static void m_sclk(int v)
{
    if (v && !clk && !(pulses == 0 && !fresh)) {
        fresh = 0;
        if (pulses == 0) {
            long c = 5000 + (long)load_g * (5000000L / CAPACITY_G) * gain_now / 128 + rand() % 201 - 100;
            if (sel) c = -c;
            if (c > 0x7FFFFF) c = 0x7FFFFF;       /* a real ADC clips, it does not wrap */
            if (c < -0x800000) c = -0x800000;
            word = (uint32_t)c & 0xFFFFFF;
        }
        out_bit = pulses < 24 ? (word >> (23 - pulses)) & 1 : 1;
        if (++pulses == 25) { pulses = 0; busy = 1; }
    }
    clk = v;
}
/* With SCLK low this is a ready check: always ready. */
static int  m_dout(void)
{
    if (adc_state == 2) return 0;
    if (!clk) {
        fresh = 1;
        if (busy) { busy = 0; return 1; }     /* high right after a read */
        return adc_state == 1;
    }
    return out_bit;
}
static uint32_t m_millis(void) { return sim_ms; }
static void m_pin(int v) { (void)v; }
static void m_a0(int v) { sel = v; }
static void m_delay(uint32_t u) { (void)u; }
static void m_gain(int a, int b) { static const int t[] = {1, 2, 64, 128}; gain_now = t[a * 2 + b]; }
static const ads1232_io_t io = { m_sclk, m_pin, m_a0, m_dout, m_delay, m_gain, m_pin, m_millis };

/* Read a line, run it, and take 400 samples before the next prompt. */
/* The two flash pages live in a file, so they survive restarting. */
#define FLASH_FILE "sim_flash.bin"
static uint8_t flash[2][STORAGE_PAGE_SIZE];
static bool keep(void)
{
    FILE *f = fopen(FLASH_FILE, "wb");
    if (!f) return false;
    bool ok = fwrite(flash, sizeof flash, 1, f) == 1;
    return fclose(f) == 0 && ok;
}
static void f_read(int p, void *dst, size_t n) { memcpy(dst, flash[p], n); }
static bool f_erase(int p) { memset(flash[p], 0xFF, STORAGE_PAGE_SIZE); return keep(); }
static bool f_write(int p, const void *src, size_t n) { memcpy(flash[p], src, n); return keep(); }
static const storage_io_t store = { f_read, f_erase, f_write };

int main(void)
{
    app_t a; char line[64], out[768];
    app_init(&a, &io, LC_CHANNEL);
    memset(flash, 0xFF, sizeof flash);
    FILE *fp = fopen(FLASH_FILE, "rb");
    if (fp) {
        if (fread(flash, sizeof flash, 1, fp) != 1) memset(flash, 0xFF, sizeof flash);
        fclose(fp);
    }
    puts(storage_start(&a, &store) ? "saved settings loaded" : "no saved settings, using defaults");
    puts("simulator: type help, load <grams>, adc off|low|on, exit");
    for (;;) {
        for (int i = 0; i < 400; i++) { sim_ms += 12; app_poll(&a); }
        printf("> "); fflush(stdout);
        if (!fgets(line, sizeof line, stdin)) return 0;
        line[strcspn(line, "\r\n")] = 0;
        if (!strcmp(line, "exit") || !strcmp(line, "quit") || !strcmp(line, "q")) return 0;
        if (sscanf(line, "load %d", &load_g) == 1) continue;
        if (!strcmp(line, "adc off")) { adc_state = 1; continue; }
        if (!strcmp(line, "adc low")) { adc_state = 2; continue; }
        if (!strcmp(line, "adc on"))  { adc_state = 0; continue; }
        cli_exec(&a, line, out, sizeof out);
        fputs(out, stdout);
    }
}
