/**
 * @file  sim.c
 * PC simulator: the real application and commands with a fake ADS1232.
 * Extra commands: load <grams>, exit (or quit, q, Ctrl+D).
 */
/* PC simulator: the real app and commands with a fake ADS1232.
   Extra commands: load <grams>, exit (or quit, q, Ctrl+D) */
#define _POSIX_C_SOURCE 200809L
#include <errno.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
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

static uint32_t wall_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint32_t)t.tv_nsec / 1000000u);
}

static bool command(app_t *a, char *line, char *out, size_t n)
{
    if (!strcmp(line, "exit") || !strcmp(line, "quit") || !strcmp(line, "q")) return false;
    if (sscanf(line, "load %d", &load_g) == 1) return true;
    if (!strcmp(line, "adc off")) { adc_state = 1; return true; }
    if (!strcmp(line, "adc low")) { adc_state = 2; return true; }
    if (!strcmp(line, "adc on"))  { adc_state = 0; return true; }
    cli_exec(a, line, out, n);
    fputs(out, stdout);
    return true;
}

int main(void)
{
    app_t a; char line[64], out[768];
    size_t line_len = 0;
    bool line_overflow = false;
    uint32_t wall = 0, last_sample = 0;
    if (setvbuf(stdin, NULL, _IONBF, 0) != 0) {
        fputs("err configuring input\n", stderr);
        return EXIT_FAILURE;
    }
    memset(flash, 0xFF, sizeof flash);
    FILE *fp = fopen(FLASH_FILE, "rb");
    if (fp) {
        if (fread(flash, sizeof flash, 1, fp) != 1) {
            fputs("err reading simulator storage\n", stderr);
            fclose(fp);
            return EXIT_FAILURE;
        }
        if (fclose(fp) != 0) {
            perror("closing simulator storage");
            return EXIT_FAILURE;
        }
    } else if (errno != ENOENT) {
        perror("opening simulator storage");
        return EXIT_FAILURE;
    }
    bool restored = storage_start(&a, &io, LC_CHANNEL, &store);
    puts(a.storage_fault ? "storage error, channel locked; type unlock yes to recover" :
         restored ? "saved settings loaded" :
         "no saved settings, using defaults");
    puts("simulator: type help, load <grams>, adc off|low|on, exit");
    for (;;) {
        if (a.stream_mode == CLI_STREAM_OFF) {
            for (int i = 0; i < 400; i++) { sim_ms += 12; app_poll(&a); }
            printf("> "); fflush(stdout);
            if (!fgets(line, sizeof line, stdin)) return 0;
            line[strcspn(line, "\r\n")] = 0;
            if (!command(&a, line, out, sizeof out)) return 0;
            if (a.stream_mode != CLI_STREAM_OFF) {
                wall = wall_ms();
                last_sample = sim_ms;
                line_len = 0;
                line_overflow = false;
                fflush(stdout);
            }
            continue;
        }

        uint32_t now = wall_ms();
        sim_ms += now - wall;
        wall = now;
        if (sim_ms - last_sample >= (uint32_t)(1000 / a.sps)) {
            last_sample = sim_ms;
            app_poll(&a);
        }
        if (cli_stream_poll(&a, out, sizeof out)) {
            fputs(out, stdout);
            fflush(stdout);
        }
        struct pollfd input = { STDIN_FILENO, POLLIN, 0 };
        int ready = poll(&input, 1, 10);
        if (ready < 0) {
            if (errno == EINTR) continue;
            perror("poll");
            return EXIT_FAILURE;
        }
        if (input.revents & (POLLERR | POLLNVAL)) {
            fputs("err reading input\n", stderr);
            return EXIT_FAILURE;
        }
        if (input.revents & (POLLIN | POLLHUP)) {
            char c;
            ssize_t count = read(STDIN_FILENO, &c, 1);
            if (count < 0) {
                if (errno == EINTR) continue;
                perror("read");
                return EXIT_FAILURE;
            }
            if (!count) return 0;
            if (c == '\n') {
                if (line_len && line[line_len - 1] == '\r') line_len--;
                if (line_overflow) fputs("err, command too long\n", stdout);
                else if (line_len) {
                    line[line_len] = 0;
                    if (!command(&a, line, out, sizeof out)) return 0;
                }
                line_len = 0;
                line_overflow = false;
                fflush(stdout);
            } else if (line_len < sizeof line - 1) {
                line[line_len++] = c;
            } else {
                line_overflow = true;
            }
        }
    }
}
