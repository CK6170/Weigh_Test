/**
 * @file  cli.c
 * Command parser. Lines are "command [value] [value2]"; see HELP.
 * All weighing commands act on the selected channel.
 * It only builds the reply text, so the caller handles input and output.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "cli.h"
#include "storage.h"

static const char HELP[] =
    "b (brut counts) | w | z | t (again clears) | t <grams> (preset)\r\n"
    "calibration: zero, then cal <grams> | cal cancel\r\n"
    "save | defaults yes | x (eeprom) | n (eeprom hex)\r\n"
    "ch 1|2 | lock | unlock | gain 1|2|64|128 | rate 10|80 | info | id\r\n"
    "interval single|dual (saves; changing clears tare)\r\n"
    "stream b|w|both (default 250 ms) | stream raw (every sample) | stream off\r\n"
    "filter 0..4 (0=3x4 1=4x3 2=6x2 3=4x4 4=8x4) | filter <taps> <stages>\r\n";

/**
 * Format the selected channel's raw or weight report, including fault status.
 * @param weight zero for raw counts, nonzero for weight
 * @param out output buffer of n bytes
 */
static void show(const app_t *a, int weight, char *out, size_t n)
{
    const scale_t *s = &a->scale[a->ch];
    int ch = a->ch + 1;
    if (a->adc_fault)
        snprintf(out, n, "ch%d adc error\r\n", ch);
    else if (a->storage_fault)
        snprintf(out, n, "ch%d storage error, unlock yes to recover\r\n", ch);
    else if (weight && scale_saturated(s))
        snprintf(out, n, "ch%d adc saturated\r\n", ch);
    else if (weight && s->calibration_pending)
        snprintf(out, n, "ch%d calibration pending\r\n", ch);
    else if (!s->n)
        snprintf(out, n, "ch%d no data yet\r\n", ch);
    else if (!weight)
        snprintf(out, n, "ch%d last=%ld avg=%ld\r\n",
                 ch, (long)s->last_raw, (long)scale_counts(s));
    else if (!s->calibrated)
        snprintf(out, n, "ch%d not calibrated\r\n", ch);
    else if (a->initial_zero[a->ch] == INITIAL_ZERO_OUT_OF_RANGE)
        snprintf(out, n, "ch%d zero error, unload the platform\r\n", ch);
    else if (a->initial_zero[a->ch] == INITIAL_ZERO_PENDING)
        snprintf(out, n, "ch%d initial zero pending\r\n", ch);
    else if (!s->hist_n)
        snprintf(out, n, "ch%d filter settling\r\n", ch);
    else
        snprintf(out, n, "ch%d net=%ld g %s=%ld g %s%s%s\r\n",
                 ch, (long)scale_net_g(s), s->preset_tare ? "pt" : "tare",
                 (long)s->tare_g, scale_stable(s) ? "stable" : "moving",
                 scale_overload(s) ? " overload" : "",
                 scale_center_zero(s) ? " center zero" : "");
}

/**
 * Produce a due periodic report or dequeue one raw sample; never waits.
 * @param out output buffer of n bytes
 * @param interval_ms minimum time between periodic reports; ignored for raw
 * @return true if a report was written, false if none is due
 */
bool cli_stream_poll_interval(app_t *a, char *out, size_t n, uint32_t interval_ms)
{
    if (a->stream_mode == CLI_STREAM_RAW) {
        /* Numbers count queued samples after settling, not every ADC conversion.
           A gap indicates a dropped queued sample. */
        if (a->raw_out == a->raw_in) return false;
        snprintf(out, n, "%lu,%ld\r\n", (unsigned long)a->raw_out,
                 (long)a->raw_q[a->raw_out % RAW_QUEUE]);
        a->raw_out++;
        return true;
    }
    uint32_t now = a->io->millis();
    if (a->stream_mode == CLI_STREAM_OFF || now - a->stream_last_ms < interval_ms)
        return false;
    a->stream_last_ms = now;
    out[0] = 0;
    if (a->stream_mode == CLI_STREAM_B || a->stream_mode == CLI_STREAM_BOTH)
        show(a, 0, out, n);
    if (a->stream_mode == CLI_STREAM_W || a->stream_mode == CLI_STREAM_BOTH) {
        size_t used = strlen(out);
        show(a, 1, out + used, n - used);
    }
    return true;
}

/** Poll the stream using the firmware's default periodic interval. */
bool cli_stream_poll(app_t *a, char *out, size_t n)
{
    return cli_stream_poll_interval(a, out, n, CLI_STREAM_INTERVAL_MS);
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
    char cmd[12] = "", p1[12] = "", p2[4] = "";
    /* field widths prevent overflow of the small buffers */
    sscanf(line, "%11s %11s %3s", cmd, p1, p2);
    char *end;
    long v = strtol(p1, &end, 10);
    int has = p1[0] && !*end;          /* p1 is present and a whole number */
    scale_t *s = &a->scale[a->ch];
    bool ok = false;

    if (!strcmp(cmd, "id")) {
        snprintf(out, n, "%s", p1[0] ? "err, type: id\r\n" :
                 "id weigh_test protocol=1\r\n");
        return;
    }
    if (!strcmp(cmd, "b"))    { show(a, 0, out, n); return; }
    if (!strcmp(cmd, "x"))    { storage_describe(a, out, n); return; }
    if (!strcmp(cmd, "n"))    { storage_hex(a, out, n); return; }
    if (!strcmp(cmd, "w"))    { show(a, 1, out, n); return; }
    if (!strcmp(cmd, "help")) { snprintf(out, n, "%s", HELP); return; }
    if (!strcmp(cmd, "stream")) {
        cli_stream_mode_t mode = CLI_STREAM_OFF;
        bool valid = !p2[0];
        if (!strcmp(p1, "b")) mode = CLI_STREAM_B;
        else if (!strcmp(p1, "w")) mode = CLI_STREAM_W;
        else if (!strcmp(p1, "both")) mode = CLI_STREAM_BOTH;
        else if (!strcmp(p1, "raw")) mode = CLI_STREAM_RAW;
        else if (!strcmp(p1, "off")) mode = CLI_STREAM_OFF;
        else valid = false;
        if (!valid) {
            snprintf(out, n, "err, type: stream b|w|both|raw|off\r\n");
            return;
        }
        a->stream_mode = mode;
        a->raw_in = a->raw_out = 0;       /* numbering starts at 0 */
        a->stream_last_ms = a->io->millis();
        snprintf(out, n, "ok stream %s\r\n", p1);
        return;
    }
    if (!strcmp(cmd, "info")) {
        char name[24], ver[6];
        uint16_t version;
        app_filter_name(a->taps, a->stages, name, sizeof name);
        if (storage_active_version(a, &version))
            snprintf(ver, sizeof ver, "%u", (unsigned)version);
        else
            strcpy(ver, "none");
        snprintf(out, n, "ch=%d lock=%s storage=%s ver=%s interval=%s gain=%d rate=%d filter=%s adc=%s\r\n",
                 a->ch + 1, a->channel_locked ? "on" : "off",
                 a->storage_fault ? "error" : "ok", ver,
                 a->scale[0].dual_interval ? "dual" : "single", a->gain, a->sps,
                 name, a->adc_fault ? "error" : "ok");
        return;
    }
    if (!strcmp(cmd, "lock") || !strcmp(cmd, "unlock")) {
        bool locked = !strcmp(cmd, "lock");
        if (a->storage_fault && (locked || strcmp(p1, "yes") || p2[0])) {
            snprintf(out, n, "err storage invalid, type unlock yes to recover\r\n");
            return;
        } else if (!a->storage_fault && p1[0]) {
            snprintf(out, n, "err, type %s\r\n", cmd);
            return;
        }
        if (!a->store) {
            snprintf(out, n, "err %s ch%d, no storage\r\n", cmd, a->ch + 1);
        } else if (!(a->storage_fault ? storage_recover_unlock(a) :
                     storage_save_lock(a, locked))) {
            snprintf(out, n, "err %s ch%d, save failed\r\n", cmd, a->ch + 1);
        } else {
            a->channel_locked = locked;
            a->storage_fault = false;
            snprintf(out, n, "ok %s ch%d, saved\r\n", cmd, a->ch + 1);
        }
        return;
    }
    if (a->storage_fault) {
        snprintf(out, n, "err storage invalid, type unlock yes to recover\r\n");
        return;
    }
    if (!strcmp(cmd, "interval")) {
        if (p2[0] || (strcmp(p1, "single") && strcmp(p1, "dual"))) {
            snprintf(out, n, "err, type: interval single|dual\r\n");
            return;
        }
        bool dual = !strcmp(p1, "dual");
        bool changed = a->scale[0].dual_interval != dual;
        bool staged = (a->scale[0].calibration_pending && a->scale[0].calibration_zero_valid) ||
                      (a->scale[1].calibration_pending && a->scale[1].calibration_zero_valid);
        if (!a->store)
            snprintf(out, n, "err interval, no storage\r\n");
        else if (!storage_save_interval(a, dual))
            snprintf(out, n, "err interval, save failed\r\n");
        else {
            /* Apply only after persistence succeeds, so failure keeps the tares. */
            app_set_interval(a, dual);
            snprintf(out, n, "ok interval %s, saved%s%s\r\n", p1,
                     changed ? ", tare cleared" : "",
                     changed && staged ? ", repeat zero" : "");
        }
        return;
    }
    if (!strcmp(cmd, "cal") && !strcmp(p1, "cancel") && !p2[0]) {
        if (!s->calibration_pending)
            snprintf(out, n, "err cal ch%d, no calibration pending\r\n", a->ch + 1);
        else {
            scale_cancel_calibration(s);
            snprintf(out, n, "ok cal cancelled ch%d\r\n", a->ch + 1);
        }
        return;
    }
    if (!strcmp(cmd, "cal")) {
        scale_calibration_t cal;
        if (s->calibration_pending && !s->calibration_zero_valid) {
            snprintf(out, n, "err cal ch%d, repeat zero\r\n", a->ch + 1);
            return;
        }
        if (!has || v <= 0 || v > CAPACITY_G ||
            !scale_prepare_calibration(s, (int32_t)v, &cal)) {
            snprintf(out, n, "err cal ch%d\r\n", a->ch + 1);
            return;
        }
        /* If storage exists, save the candidate before replacing the active calibration. */
        if (a->store && !storage_save_calibration(a, &cal)) {
            snprintf(out, n, "err cal ch%d, save failed\r\n", a->ch + 1);
            return;
        }
        scale_apply_calibration(s, &cal);
        a->initial_zero[a->ch] = INITIAL_ZERO_NONE;
        snprintf(out, n, "ok cal ch%d%s\r\n", a->ch + 1,
                 a->store ? ", saved" : ", not saved (no storage)");
        return;
    }
    if (!strcmp(cmd, "z"))         ok = !s->calibration_pending && scale_rezero(s);
    else if (!strcmp(cmd, "zero")) ok = scale_zero(s);
    else if (!strcmp(cmd, "t")) {
        /* no weighed tare before the initial zero is done */
        bool zeroed = a->initial_zero[a->ch] == INITIAL_ZERO_NONE ||
                      a->initial_zero[a->ch] == INITIAL_ZERO_DONE;
        if (!p1[0]) ok = !s->calibration_pending && zeroed && scale_tare(s);
        else ok = !s->calibration_pending && has && v >= 0 && v <= CAPACITY_G &&
                  scale_preset_tare(s, (int32_t)v);
    }
    else if (!strcmp(cmd, "save")) ok = storage_save(a);
    else if (!strcmp(cmd, "defaults")) {
        /* factory settings, calibration erased */
        if (strcmp(p1, "yes")) { snprintf(out, n, "type: defaults yes\r\n"); return; }
        if (a->channel_locked) {
            snprintf(out, n, "err defaults ch%d, unlock first\r\n", a->ch + 1);
            return;
        }
        app_set_channel(a, LC_CHANNEL);
        app_set_filter(a, FILTER_TAPS, FILTER_STAGES);
        app_set_interval(a, false);
        app_set_rate(a, ADC_SPS);
        app_set_gain(a, ADC_GAIN);
        ok = !a->store || storage_save(a);
    }
    else if (!strcmp(cmd, "ch")) {
        if (has && (v == 1 || v == 2) && a->channel_locked && v != a->ch + 1) {
            snprintf(out, n, "err ch ch%d, channel locked\r\n", a->ch + 1);
            return;
        }
        ok = has && (v == 1 || v == 2) && app_set_channel(a, (int)v);
    }
    else if (!strcmp(cmd, "rate")) ok = has && app_set_rate(a, (int)v);
    else if (!strcmp(cmd, "gain")) {
        ok = has && app_set_gain(a, (int)v);
        if (ok) { snprintf(out, n, "ok, now zero and calibrate again\r\n"); return; }
    }
    else if (!strcmp(cmd, "filter")) {
        if (!p2[0])                    /* one value: preset number */
            ok = has && v >= 0 && v < APP_PRESETS &&
                 app_set_filter(a, app_presets[v].taps, app_presets[v].stages);
        else {                         /* two values: taps and stages */
            long st = strtol(p2, &end, 10);
            ok = has && !*end && app_set_filter(a, (int)v, (int)st);
        }
    }
    else { snprintf(out, n, "err, type help\r\n"); return; }

    if (ok && !strcmp(cmd, "z"))
        a->initial_zero[a->ch] = INITIAL_ZERO_NONE;

    snprintf(out, n, "%s %s ch%d\r\n", ok ? "ok" : "err", cmd, a->ch + 1);
}
