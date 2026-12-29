/**
 * @file  storage.c
 * Record format, CRC and the two-page update scheme.
 * The z zero and the tare are not stored.
 */
#include <string.h>
#include "storage.h"

#define MAGIC   0x57454947u   /* "WEIG" */
#define VERSION 1u            /* change when the record layout changes */

typedef struct {
    uint32_t magic, version, seq;
    int32_t  channel, gain, sps, taps, stages;
    struct { int32_t zero_counts; float counts_per_g; int32_t calibrated; } cal[2];
    uint32_t crc;             /* last, so an interrupted write is detected */
} record_t;

_Static_assert(sizeof(record_t) <= STORAGE_PAGE_SIZE, "record too large");

/* CRC-32 (polynomial 0xEDB88320) */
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

static bool load_page(const storage_io_t *io, int page, record_t *r)
{
    io->read(page, r, sizeof *r);
    return r->magic == MAGIC && r->version == VERSION &&
           r->crc == crc32(r, offsetof(record_t, crc));
}

/* @return page holding the newest valid record (copied to r), or -1. */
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

bool storage_start(app_t *a, const storage_io_t *io)
{
    record_t r;
    a->store = io;
    if (newest(io, &r) < 0) return false;

    /* settings first: changing the gain clears the calibration */
    app_set_gain(a, r.gain);
    app_set_rate(a, r.sps);
    app_set_filter(a, r.taps, r.stages);
    app_set_channel(a, r.channel);
    if (a->gain != r.gain) return false;     /* calibration would not match */

    for (int i = 0; i < 2; i++) {
        float k = r.cal[i].counts_per_g;
        if (!r.cal[i].calibrated || k == 0.0f || k != k) continue;
        a->scale[i].zero_counts = r.cal[i].zero_counts;
        a->scale[i].counts_per_g = k;
        a->scale[i].calibrated = true;
    }
    return true;
}

bool storage_save(app_t *a)
{
    if (!a->store) return false;
    record_t old, r, check;
    int page = newest(a->store, &old);

    memset(&r, 0, sizeof r);                 /* no random padding in the CRC */
    r.magic = MAGIC;
    r.version = VERSION;
    r.seq = page < 0 ? 1 : old.seq + 1;
    r.channel = a->ch + 1;
    r.gain = a->gain;
    r.sps = a->sps;
    r.taps = a->taps;
    r.stages = a->stages;
    for (int i = 0; i < 2; i++) {
        r.cal[i].zero_counts = a->scale[i].zero_counts;
        r.cal[i].counts_per_g = a->scale[i].counts_per_g;
        r.cal[i].calibrated = a->scale[i].calibrated;
    }
    r.crc = crc32(&r, offsetof(record_t, crc));

    int target = page == 0 ? 1 : 0;          /* never the newest good page */
    if (!a->store->erase(target)) return false;
    if (!a->store->write(target, &r, sizeof r)) return false;
    return load_page(a->store, target, &check) && check.seq == r.seq;
}
