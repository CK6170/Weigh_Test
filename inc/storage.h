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
 * Call once at startup: initialise the ADC on the saved channel, then restore
 * saved settings.
 * Returns false if no valid record exists; damaged records lock the channel.
 */
bool storage_start(app_t *a, const ads1232_io_t *adc, int default_channel,
                   const storage_io_t *io);
/** Save settings and calibration. @return false if writing or verifying fails. */
bool storage_save(app_t *a);
/** Save settings with a replacement calibration for the selected channel. */
bool storage_save_calibration(app_t *a, const scale_calibration_t *cal);
/** Save settings with the proposed channel-lock state. */
bool storage_save_lock(app_t *a, bool locked);
/** Save settings with the proposed interval mode. */
bool storage_save_interval(app_t *a, bool dual);
/** Save an unlocked recovery record and clear any remaining damaged page. */
bool storage_recover_unlock(app_t *a);
/** Get the newest valid saved record's version; false if no record exists. */
bool storage_active_version(const app_t *a, uint16_t *version);
/** Describe both pages field by field ("x" command). */
void storage_describe(const app_t *a, char *out, size_t n);
/** Hex dump of the record area of both pages ("n" command). */
void storage_hex(const app_t *a, char *out, size_t n);
#endif
