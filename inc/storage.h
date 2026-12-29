/**
 * @file  storage.h
 * Calibration and settings in non-volatile memory, used like an EEPROM.
 * Two pages are written alternately, so a power failure during a save
 * leaves the previous record intact.
 */
#ifndef STORAGE_H
#define STORAGE_H
#include <stddef.h>
#include "app.h"

#define STORAGE_PAGE_SIZE 1024
#define STORAGE_SIGNATURE 0x4826u   /* first 2 bytes of a record (stored 26 48) */

/** Page access functions; page is 0 or 1. */
struct storage_io {
    void (*read)(int page, void *dst, size_t n);
    bool (*erase)(int page);
    bool (*write)(int page, const void *src, size_t n);   /* n is even */
};

/**
 * Remember the memory to use and apply the newest saved record.
 * Call after app_init(). @return false if there is none (defaults stay).
 */
bool storage_start(app_t *a, const storage_io_t *io);
/** Save settings and calibration. @return false if writing or verifying fails. */
bool storage_save(app_t *a);
/** Describe both pages field by field ("x" command). */
void storage_describe(const app_t *a, char *out, size_t n);
/** Hex dump of the record area of both pages ("n" command). */
void storage_hex(const app_t *a, char *out, size_t n);
#endif
