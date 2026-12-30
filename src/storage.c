/**
 * @file  storage.c
 * Record format, CRC and the two-page update scheme.
 * The z zero and the tare are not stored.
 */
#include <stdarg.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "storage.h"

/* v2-v4 store counts/g; v5 stores signed grams/count in the same slot. */
#define VERSION 5u
#define INTERVAL_VERSION 4u
#define LOCK_VERSION 3u
#define LEGACY_VERSION 2u

typedef struct {
    uint16_t signature, version;
    uint32_t seq;
    int32_t  channel, gain, sps, taps, stages;
    struct { int32_t zero_counts; float span; int32_t calibrated; } cal[2];
    uint32_t crc;
} legacy_record_t;

typedef struct {
    uint16_t signature, version;
    uint32_t seq;
    int32_t  channel, gain, sps, taps, stages;
    struct { int32_t zero_counts; float span; int32_t calibrated; } cal[2];
    int32_t locked;
    uint32_t crc;
} lock_record_t;

typedef struct {
    uint16_t signature, version;
    uint32_t seq;
    int32_t  channel, gain, sps, taps, stages;
    struct { int32_t zero_counts; float span; int32_t calibrated; } cal[2];
    int32_t locked;
    int32_t dual_interval;
    uint32_t crc;             /* last, so an interrupted write is detected */
} record_t;

_Static_assert(sizeof(record_t) <= STORAGE_PAGE_SIZE, "record too large");
_Static_assert(offsetof(record_t, locked) == offsetof(legacy_record_t, crc),
               "legacy record layout changed");
_Static_assert(offsetof(record_t, dual_interval) == offsetof(lock_record_t, crc),
               "version-3 record layout changed");

/** Compute CRC-32 over n bytes using the reflected polynomial 0xEDB88320. */
static uint32_t crc32(const void *data, size_t n)
{
    const uint8_t *p = data;
    uint32_t c = 0xFFFFFFFFu;
    while (n--) {
        c ^= *p++;
        for (int i = 0; i < 8; i++) c = (c >> 1) ^ (0xEDB88320u & (0u - (c & 1u)));
    }
    return ~c;
}

/**
 * Read and validate a page, then convert legacy counts-per-gram values to span.
 * The CRC is checked against the original version's bytes before conversion.
 * @param page storage page, 0 or 1
 * @param r receives the normalized record when successful
 * @return true if signature, version, CRC, settings and calibration are valid
 */
static bool load_page(const storage_io_t *io, int page, record_t *r)
{
    io->read(page, r, sizeof *r);
    if (r->signature != STORAGE_SIGNATURE) return false;
    /* Validate the original bytes before filling fields absent in old formats. */
    if (r->version == LEGACY_VERSION) {
        legacy_record_t old;
        memcpy(&old, r, sizeof old);
        if (old.crc != crc32(&old, offsetof(legacy_record_t, crc))) return false;
        r->locked = 0;
        r->dual_interval = 0;
        r->crc = old.crc;
    } else if (r->version == LOCK_VERSION) {
        lock_record_t old;
        memcpy(&old, r, sizeof old);
        if (old.crc != crc32(&old, offsetof(lock_record_t, crc))) return false;
        r->dual_interval = 0;
        r->crc = old.crc;
    } else if ((r->version != VERSION && r->version != INTERVAL_VERSION) ||
               r->crc != crc32(r, offsetof(record_t, crc))) return false;
    for (int i = 0; i < 2; i++) {
        if (r->cal[i].calibrated != 0 && r->cal[i].calibrated != 1) return false;
        if (!r->cal[i].calibrated) continue;
        float factor = r->cal[i].span;
        if (r->version < VERSION) {
            if (!isfinite(factor) || factor == 0.0f) return false;
            r->cal[i].span = 1.0f / factor;
        }
        if (!scale_span_valid(r->cal[i].span)) return false;
    }
    return (r->channel == 1 || r->channel == 2) &&
           (r->locked == 0 || r->locked == 1) &&
           (r->dual_interval == 0 || r->dual_interval == 1) &&
           (r->gain == 1 || r->gain == 2 || r->gain == 64 || r->gain == 128) &&
           (r->sps == 10 || r->sps == 80) &&
           r->taps >= 1 && r->taps <= FILTER_MAX_TAPS &&
           r->stages >= 1 && r->stages <= FILTER_MAX_STAGES;
}

/** @return page holding the newest valid record (copied to r), or -1. */
static int newest(const storage_io_t *io, record_t *r)
{
    record_t t;
    int found = -1;
    for (int page = 0; page < 2; page++) {
        if (load_page(io, page, &t) && (found < 0 || t.seq > r->seq)) {
            *r = t;
            found = page;
        }
    }
    return found;
}

/** @return true and write the newest valid record version, if one exists. */
bool storage_active_version(const app_t *a, uint16_t *version)
{
    record_t r;
    if (!a->store || newest(a->store, &r) < 0) return false;
    *version = r.version;
    return true;
}

/** @return true if the record-sized area of the page contains only erased bytes. */
static bool page_blank(const storage_io_t *io, int page)
{
    uint8_t bytes[sizeof(record_t)];
    io->read(page, bytes, sizeof bytes);
    for (size_t i = 0; i < sizeof bytes; i++)
        if (bytes[i] != 0xff) return false;
    return true;
}

/**
 * Initialize the application on the saved channel and restore valid settings.
 * A nonblank invalid page sets storage_fault and locks the channel even when
 * the other page can be restored.
 * @param default_channel channel to use if no valid record is found
 * @return true if a valid record was restored
 */
bool storage_start(app_t *a, const ads1232_io_t *adc, int default_channel,
                   const storage_io_t *io)
{
    record_t r;
    bool found = newest(io, &r) >= 0;
    /* Do not silently use an older unlocked record if another page is damaged. */
    bool damaged = false;
    for (int page = 0; page < 2; page++) {
        record_t check;
        if (!load_page(io, page, &check) && !page_blank(io, page)) damaged = true;
    }
    app_init(a, adc, found ? r.channel : default_channel);
    a->store = io;
    if (!found) {
        if (damaged) a->channel_locked = a->storage_fault = true;
        return false;
    }

    /* settings first: changing the gain clears the calibration */
    app_set_gain(a, r.gain);
    app_set_rate(a, r.sps);
    app_set_filter(a, r.taps, r.stages);
    app_set_interval(a, r.dual_interval != 0);
    a->channel_locked = r.locked != 0 || damaged;
    a->storage_fault = damaged;

    for (int i = 0; i < 2; i++) {
        if (!r.cal[i].calibrated) continue;
        scale_calibration_t cal = { r.cal[i].zero_counts, r.cal[i].span };
        scale_apply_calibration(&a->scale[i], &cal);
    }
    /* each channel gets its initial zero the first time it is read */
    for (int i = 0; i < 2; i++)
        if (a->scale[i].calibrated) a->initial_zero[i] = INITIAL_ZERO_PENDING;
    return true;
}

/**
 * Write a new record to the page opposite the newest valid one and read it
 * back. The candidate calibration, lock and interval override active values
 * only in the record; this function does not apply them to the application.
 * @param cal proposed selected-channel calibration, or NULL to keep the current one
 * @return false if storage, calibration validation, erase, write or verification fails
 */
static bool save(app_t *a, const scale_calibration_t *cal, bool locked, bool dual)
{
    if (!a->store || (cal && !scale_span_valid(cal->span))) return false;
    record_t old, r, check;
    int page = newest(a->store, &old);

    memset(&r, 0, sizeof r);                 /* no random padding in the CRC */
    r.signature = STORAGE_SIGNATURE;
    r.version = VERSION;
    r.seq = page < 0 ? 1 : old.seq + 1;
    r.channel = a->ch + 1;
    r.gain = a->gain;
    r.sps = a->sps;
    r.taps = a->taps;
    r.stages = a->stages;
    r.locked = locked;
    r.dual_interval = dual;
    for (int i = 0; i < 2; i++) {
        if (a->scale[i].calibrated && !scale_span_valid(a->scale[i].span)) return false;
        r.cal[i].zero_counts = a->scale[i].zero_counts;
        r.cal[i].span = a->scale[i].span;
        r.cal[i].calibrated = a->scale[i].calibrated;
    }
    if (cal) {
        r.cal[a->ch].zero_counts = cal->zero_counts;
        r.cal[a->ch].span = cal->span;
        r.cal[a->ch].calibrated = true;
    }
    r.crc = crc32(&r, offsetof(record_t, crc));

    int target = page == 0 ? 1 : 0;          /* never the newest good page */
    if (!a->store->erase(target)) return false;
    if (!a->store->write(target, &r, sizeof r)) return false;
    /* A valid CRC alone does not prove that the proposed settings were saved. */
    return load_page(a->store, target, &check) && !memcmp(&check, &r, sizeof r);
}

/** Save current settings and calibrations without changing application state. */
bool storage_save(app_t *a) { return save(a, NULL, a->channel_locked, a->scale[0].dual_interval); }

/** Save a proposed calibration without activating it. */
bool storage_save_calibration(app_t *a, const scale_calibration_t *cal)
{
    return save(a, cal, a->channel_locked, a->scale[0].dual_interval);
}

/** Save a proposed channel-lock state without applying it. */
bool storage_save_lock(app_t *a, bool locked)
{
    return save(a, NULL, locked, a->scale[0].dual_interval);
}

/** Save a proposed interval mode without applying it. */
bool storage_save_interval(app_t *a, bool dual)
{
    return save(a, NULL, a->channel_locked, dual);
}

/**
 * Save an unlocked recovery record before erasing remaining damaged pages.
 * @return false if saving or erasing fails; the caller retains the fault and lock
 */
bool storage_recover_unlock(app_t *a)
{
    /* Keep a valid recovery record before erasing any other damaged page. */
    if (!storage_save_lock(a, false)) return false;
    for (int page = 0; page < 2; page++) {
        record_t r;
        if (!load_page(a->store, page, &r) && !page_blank(a->store, page) &&
            !a->store->erase(page)) return false;
    }
    return true;
}

/** Append formatted text to a null-terminated buffer without overrunning it. */
static void add(char *out, size_t n, const char *fmt, ...)
{
    size_t used = strlen(out);
    va_list ap;
    va_start(ap, fmt);
    if (used < n) vsnprintf(out + used, n - used, fmt, ap);
    va_end(ap);
}

/**
 * Describe each storage page, its validity and saved fields.
 * @param out output buffer of n bytes; n must be nonzero
 */
void storage_describe(const app_t *a, char *out, size_t n)
{
    out[0] = 0;
    if (!a->store) { add(out, n, "no eeprom\r\n"); return; }
    record_t r;
    int active = newest(a->store, &r);
    for (int page = 0; page < 2; page++) {
        bool ok = load_page(a->store, page, &r);
        add(out, n, "page %d: sig=0x%04x ", page, (unsigned)r.signature);
        if (!ok) {
            add(out, n, "%s\r\n", r.signature != STORAGE_SIGNATURE ? "bad signature" :
                r.version != VERSION && r.version != INTERVAL_VERSION &&
                r.version != LOCK_VERSION && r.version != LEGACY_VERSION ?
                "old version" : "invalid record");
            continue;
        }
        add(out, n, "ver=%u seq=%lu crc=0x%08lx%s\r\n", (unsigned)r.version,
            (unsigned long)r.seq, (unsigned long)r.crc, page == active ? " active" : "");
        char name[24];
        app_filter_name((int)r.taps, (int)r.stages, name, sizeof name);
        add(out, n, "  ch=%ld lock=%s interval=%s gain=%ld rate=%ld filter=%s\r\n",
            (long)r.channel, r.locked ? "on" : "off",
            r.dual_interval ? "dual" : "single", (long)r.gain, (long)r.sps, name);
        for (int i = 0; i < 2; i++) {
            if (!r.cal[i].calibrated) {
                add(out, n, "  ch%d not calibrated\r\n", i + 1);
                continue;
            }
            /* Scientific notation without printf float support or large casts. */
            float span = r.cal[i].span, magnitude = fabsf(span);
            int exponent = 0;
            while (magnitude < 1.0f) { magnitude *= 10.0f; exponent--; }
            while (magnitude >= 10.0f) { magnitude /= 10.0f; exponent++; }
            unsigned long m = (unsigned long)(magnitude * 1000000.0f + 0.5f);
            if (m >= 10000000ul) { m = 1000000ul; exponent++; }
            add(out, n, "  ch%d zcal=%ld span=%s%lu.%06lue%d g/count\r\n", i + 1,
                (long)r.cal[i].zero_counts, span < 0 ? "-" : "",
                m / 1000000ul, m % 1000000ul, exponent);
        }
    }
}

/**
 * Format a hexadecimal dump of the record area on both storage pages.
 * @param out output buffer of n bytes; n must be nonzero
 */
void storage_hex(const app_t *a, char *out, size_t n)
{
    out[0] = 0;
    if (!a->store) { add(out, n, "no eeprom\r\n"); return; }
    for (int page = 0; page < 2; page++) {
        uint8_t b[sizeof(record_t)];
        a->store->read(page, b, sizeof b);
        add(out, n, "page %d\r\n", page);
        for (size_t i = 0; i < sizeof b; i++) {
            if (i % 16 == 0) add(out, n, "%03x:", (unsigned)i);
            add(out, n, " %02x", (unsigned)b[i]);
            if (i % 16 == 15 || i == sizeof b - 1) add(out, n, "\r\n");
        }
    }
}
