/**
 * @file  cli.c
 * Command parser. Lines are "command [value] [channel]"; see HELP.
 * It only builds the reply text, so the caller handles input and output.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cli.h"

static const char HELP[] =
    "raw | w | z [ch]\r\n"
    "tare [chN] (again clears) | tare <grams> [ch] (preset)\r\n"
    "calibration: zero [ch], then cal <grams> [ch]\r\n"
    "gain 1|2|64|128 | rate 10|80 | mode 1|2|3 (3=both) | info\r\n"
    "filter <taps 1-32> <stages 1-4>\r\n";

/**
 * Format the reply for "raw" (weight = 0) or "w" (weight = 1), one line
 * per enabled channel.
 */
static void show(const app_t *a, int weight, char *out, size_t n)
{
    size_t used = 0;
    out[0] = 0;
    for (int i = 0; i < 2 && used < n; i++) {
        if (!app_channel_enabled(a, i)) continue;
        const scale_t *s = &a->scale[i];
        if (!s->n)
            used += snprintf(out + used, n - used, "CH%d no data yet\r\n", i + 1);
        else if (!weight)
            used += snprintf(out + used, n - used, "CH%d last=%ld avg=%ld\r\n",
                             i + 1, (long)s->last_raw, (long)scale_counts(s));
        else if (!s->calibrated)
            used += snprintf(out + used, n - used, "CH%d NOT CALIBRATED\r\n", i + 1);
        else
            used += snprintf(out + used, n - used, "CH%d net=%ld g %s=%ld g %s%s\r\n",
                             i + 1, (long)scale_net_g(s), s->preset_tare ? "PT" : "tare",
                             (long)s->tare_g,
                             scale_stable(s) ? "stable" : "moving",
                             scale_overload(s) ? " OVERLOAD" : "");
    }
}

/**
 * Run one command line.
 * @param a    application state
 * @param line zero-terminated command, without CR/LF
 * @param out  receives the reply
 * @param n    size of out in bytes
 */
void cli_exec(app_t *a, const char *line, char *out, size_t n)
{
    char cmd[8] = "", p1[12] = "", p2[4] = "";
    /* Field widths prevent overflow of the small buffers. */
    sscanf(line, "%7s %11s %3s", cmd, p1, p2);
    char *end;
    long v = strtol(p1, &end, 10);
    /* has: p1 is present and is a whole number. */
    int has = p1[0] && !*end;
    bool ok = false;

    if (!strcmp(cmd, "raw")) { show(a, 0, out, n); return; }
    if (!strcmp(cmd, "w"))   { show(a, 1, out, n); return; }
    if (!strcmp(cmd, "help")) { snprintf(out, n, "%s", HELP); return; }
    if (!strcmp(cmd, "info")) {
        snprintf(out, n, "gain=%d rate=%d mode=%d filter=%dx%d\r\n",
                 a->gain, a->sps, a->mode, a->taps, a->stages);
        return;
    }
    if (!strcmp(cmd, "tare")) {
        /* tare | tare chN | tare <grams> [ch] */
        int named = !strncmp(p1, "ch", 2);
        const char *chs = named ? p1 + 2 : p2;
        int ch = !chs[0] ? (a->mode == LC_CH2_ONLY) :
                 !strcmp(chs, "1") ? 0 : !strcmp(chs, "2") ? 1 : -1;
        if (ch < 0 || !app_channel_enabled(a, ch)) { snprintf(out, n, "ERR channel\r\n"); return; }
        scale_t *s = &a->scale[ch];
        if (!p1[0] || named) ok = scale_tare(s);
        else ok = has && v >= 0 && v <= CAPACITY_G && scale_preset_tare(s, (int32_t)v);
        if (ok) snprintf(out, n, "OK CH%d tare=%ld g\r\n", ch + 1, (long)s->tare_g);
        else    snprintf(out, n, "ERR tare CH%d\r\n", ch + 1);
        return;
    }
    /* z, zero and cal share the channel selection. cal takes it as 2nd field. */
    if (!strcmp(cmd, "z") || !strcmp(cmd, "zero") || !strcmp(cmd, "cal")) {
        const char *chs = cmd[0] == 'c' ? p2 : p1;
        /* default channel: CH2 in CH2-only mode, otherwise CH1 */
        int ch = !chs[0] ? (a->mode == LC_CH2_ONLY) :
                 !strcmp(chs, "1") ? 0 : !strcmp(chs, "2") ? 1 : -1;
        if (ch < 0 || !app_channel_enabled(a, ch)) {
            snprintf(out, n, "ERR channel\r\n"); return;
        }
        scale_t *s = &a->scale[ch];
        if (!strcmp(cmd, "z"))         ok = scale_rezero(s);
        else if (!strcmp(cmd, "zero")) ok = scale_zero(s);
        else ok = has && v > 0 && v <= CAPACITY_G && scale_calibrate(s, (int32_t)v);
        snprintf(out, n, ok ? "OK %s CH%d\r\n" : "ERR %s CH%d (unstable, out of range, bad value or no load)\r\n",
                 cmd, ch + 1);
        return;
    }
    if (!strcmp(cmd, "gain")) {
        ok = has && app_set_gain(a, (int)v);
        snprintf(out, n, ok ? "OK, now zero and calibrate again\r\n" : "ERR gain\r\n");
        return;
    }
    if (!strcmp(cmd, "rate"))      ok = has && app_set_rate(a, (int)v);
    else if (!strcmp(cmd, "filter")) {
        long st = strtol(p2, &end, 10);
        ok = has && p2[0] && !*end && app_set_filter(a, (int)v, (int)st);
    }
    else if (!strcmp(cmd, "mode")) ok = has && app_set_mode(a, (int)v);
    snprintf(out, n, ok ? "OK\r\n" : "ERR, type help\r\n");
}
