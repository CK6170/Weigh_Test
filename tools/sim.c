/**
 * @file  sim.c
 * PC simulator: the real application and commands with a fake ADS1232.
 * Extra commands: load <grams> (or just <grams>), reboot, stream rate <ms>,
 * noise <grams>|off|default, adc off|low|on, exit (or quit, q, Ctrl+D).
 */
#define _POSIX_C_SOURCE 200809L
#include <ctype.h>
#include <errno.h>
#include <limits.h>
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
static int noise_g = -1;     /* -1 keeps the original +/- 100-count noise */
static uint32_t stream_interval_ms = CLI_STREAM_INTERVAL_MS;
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
            int64_t noise;
            if (noise_g < 0) {
                noise = rand() % 201 - 100;
            } else {
                int64_t amplitude = (int64_t)noise_g * (5000000L / CAPACITY_G) * gain_now / 128;
                noise = (int64_t)((uint64_t)rand() * (uint64_t)(2 * amplitude + 1) /
                                  ((uint64_t)RAND_MAX + 1)) - amplitude;
            }
            int64_t c = 5000 + (int64_t)load_g * (5000000L / CAPACITY_G) * gain_now / 128 + noise;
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
/** Return the simulated DOUT level, including post-read and injected fault states. */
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
/** @return simulated wrapping millisecond counter. */
static uint32_t m_millis(void) { return sim_ms; }
/** Ignore a pin change; the model does not simulate PDWN or SPEED timing. */
static void m_pin(int v) { (void)v; }
/** Select simulated ADC channel 0 or 1. */
static void m_a0(int v) { sel = v; }
/** Ignore microsecond delays; the model does not simulate serial timing. */
static void m_delay(uint32_t u) { (void)u; }
/** Update simulated sensitivity from the ADS1232 gain pin levels. */
static void m_gain(int a, int b) { static const int t[] = {1, 2, 64, 128}; gain_now = t[a * 2 + b]; }
static const ads1232_io_t io = { m_sclk, m_pin, m_a0, m_dout, m_delay, m_gain, m_pin, m_millis };

/* The two flash pages live in a file, so they survive restarting. */
#define FLASH_FILE "sim_flash.bin"
static uint8_t flash[2][STORAGE_PAGE_SIZE];
/** Persist both simulated flash pages to the simulator's working directory. */
static bool keep(void)
{
    FILE *f = fopen(FLASH_FILE, "wb");
    if (!f) return false;
    bool ok = fwrite(flash, sizeof flash, 1, f) == 1;
    return fclose(f) == 0 && ok;
}
/** Copy n bytes from simulated flash page p into dst. */
static void f_read(int p, void *dst, size_t n) { memcpy(dst, flash[p], n); }
/** Erase a simulated page and persist the pages. @return false on file failure. */
static bool f_erase(int p) { memset(flash[p], 0xFF, STORAGE_PAGE_SIZE); return keep(); }
/** Write n bytes to a simulated page and persist it. @return false on file failure. */
static bool f_write(int p, const void *src, size_t n) { memcpy(flash[p], src, n); return keep(); }
static const storage_io_t store = { f_read, f_erase, f_write };

/** @return the monotonic wall-clock time in wrapping milliseconds; exit on error. */
static uint32_t wall_ms(void)
{
    struct timespec t;
    if (clock_gettime(CLOCK_MONOTONIC, &t) != 0) {
        perror("clock_gettime");
        exit(EXIT_FAILURE);
    }
    return (uint32_t)((uint64_t)t.tv_sec * 1000u + (uint32_t)t.tv_nsec / 1000000u);
}

/**
 * Restart the simulated firmware and reload flash without changing simulated
 * load, noise or injected ADC faults. Streaming returns to its default interval.
 */
static void boot(app_t *a)
{
    sim_ms = 0;
    stream_interval_ms = CLI_STREAM_INTERVAL_MS;
    clk = pulses = fresh = out_bit = busy = 0;
    word = 0;
    bool restored = storage_start(a, &io, LC_CHANNEL, &store);
    puts(a->storage_fault ? "storage error, channel locked; type unlock yes to recover" :
         restored ? "saved settings loaded" :
         "no saved settings, using defaults");
}

/**
 * Parse a complete integer load in grams and update the simulated platform.
 * Invalid input prints an error and leaves the previous load unchanged.
 */
static void set_load(const char *text)
{
    char *end;
    errno = 0;
    long value = strtol(text, &end, 10);
    if (end == text || errno == ERANGE || value < INT_MIN || value > INT_MAX) {
        puts("err, type: load <integer grams>");
        return;
    }
    while (isspace((unsigned char)*end)) end++;
    if (*end) {
        puts("err, type: load <integer grams>");
        return;
    }
    load_g = (int)value;
}

/**
 * Execute a simulator-only command or forward it to the firmware console.
 * @param line null-terminated command without its line ending
 * @param out reply buffer of n bytes for forwarded console commands
 * @return false for an exit command, true to continue
 */
static bool command(app_t *a, char *line, char *out, size_t n)
{
    if (!strcmp(line, "exit") || !strcmp(line, "quit") || !strcmp(line, "q")) return false;
    if (!strcmp(line, "reboot")) {
        puts("rebooting firmware");
        boot(a);
        return true;
    }
    const char *input = line;
    while (isspace((unsigned char)*input)) input++;
    if (!strncmp(input, "load", 4) && (!input[4] || isspace((unsigned char)input[4]))) {
        set_load(input + 4);
        return true;
    }
    if (isdigit((unsigned char)*input) ||
        ((*input == '-' || *input == '+') && isdigit((unsigned char)input[1]))) {
        set_load(input);
        return true;
    }
    char first[12], second[12], value[12], extra;
    int fields = sscanf(line, "%11s %11s %11s %c", first, second, value, &extra);
    if (fields >= 2 && !strcmp(first, "stream") && !strcmp(second, "rate")) {
        char *end;
        errno = 0;
        long interval = fields == 3 ? strtol(value, &end, 10) : 0;
        if (fields != 3 || errno == ERANGE || *end || interval < 50 || interval > 500) {
            puts("err, type: stream rate <50..500 ms>");
        } else {
            stream_interval_ms = (uint32_t)interval;
            a->stream_last_ms = a->io->millis();
            printf("ok stream rate %lu ms\n", (unsigned long)stream_interval_ms);
        }
        return true;
    }
    if (!strncmp(line, "noise", 5) && (!line[5] || isspace((unsigned char)line[5]))) {
        char arg[32], extra;
        if (sscanf(line + 5, " %31s %c", arg, &extra) != 1) {
            printf("err, type: noise <0..%d grams>|off|default\n", CAPACITY_G);
        } else if (!strcmp(arg, "default")) {
            noise_g = -1;
            puts("ok noise default (+/- 100 adc counts)");
        } else if (!strcmp(arg, "off")) {
            noise_g = 0;
            puts("ok noise off");
        } else {
            char *end;
            errno = 0;
            long value = strtol(arg, &end, 10);
            if (errno == ERANGE || *end || value < 0 || value > CAPACITY_G) {
                printf("err, type: noise <0..%d grams>|off|default\n", CAPACITY_G);
            } else {
                noise_g = (int)value;
                printf("ok noise +/- %d g\n", noise_g);
            }
        }
        return true;
    }
    if (!strcmp(line, "adc off")) { adc_state = 1; return true; }
    if (!strcmp(line, "adc low")) { adc_state = 2; return true; }
    if (!strcmp(line, "adc on"))  { adc_state = 0; return true; }
    cli_exec(a, line, out, n);
    fputs(out, stdout);
    if (!strcmp(line, "help"))
        puts("simulator: stream rate <50..500 ms> (resets on reboot)");
    return true;
}

/**
 * Load simulated flash and run the interactive console. Streaming follows
 * wall time; otherwise the model advances between commands.
 * @return failure if input, clock or simulator storage initialization fails
 */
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
    boot(&a);
    puts("simulator: help, load <grams> or <grams>, reboot, stream rate <ms>,");
    puts("           noise <grams>|off|default, adc off|low|on, exit");
    for (;;) {
        if (a.stream_mode == CLI_STREAM_OFF) {
            /* Advance the model between commands; this is not wall-clock timing. */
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

        /* Streaming follows wall time so output and interactive input can coexist. */
        uint32_t now = wall_ms();
        sim_ms += now - wall;
        wall = now;
        if (sim_ms - last_sample >= (uint32_t)(1000 / a.sps)) {
            last_sample = sim_ms;
            app_poll(&a);
        }
        if (cli_stream_poll_interval(&a, out, sizeof out, stream_interval_ms)) {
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
