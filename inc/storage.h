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

/**
 * Page access functions; page is 0 or 1. read must fill all n bytes; erase
 * and write return false on failure. An erased byte must read as 0xff.
 */
struct storage_io {
    void (*read)(int page, void *dst, size_t n);
    bool (*erase)(int page);
    bool (*write)(int page, const void *src, size_t n);   /* n is even */
};

/**
 * Call once at startup: initialise the ADC on the saved channel, then restore
 * saved settings.
 * Returns false if no valid record exists. Any nonblank invalid record sets
 * storage_fault and locks the channel, even if an older record was restored.
 */
bool storage_start(app_t *a, const ads1232_io_t *adc, int default_channel,
                   const storage_io_t *io);
/** Save settings and calibration. @return false if validation or persistence fails. */
bool storage_save(app_t *a);
/**
 * Persist a proposed calibration without applying it to the scale.
 * @return false if validation or persistence fails
 */
bool storage_save_calibration(app_t *a, const scale_calibration_t *cal);
/** Save the proposed channel-lock state. @return false if persistence fails. */
bool storage_save_lock(app_t *a, bool locked);
/** Save the proposed interval mode. @return false if persistence fails. */
bool storage_save_interval(app_t *a, bool dual);
/** Persist an unlocked recovery record and erase remaining damaged pages.
 * The caller clears the in-memory fault and lock only after success.
 * @return false if saving or erasing fails */
bool storage_recover_unlock(app_t *a);
/** Get the newest valid saved record's version; false if no record exists. */
bool storage_active_version(const app_t *a, uint16_t *version);
/** Describe both pages ("x"); out must provide n > 0 bytes. */
void storage_describe(const app_t *a, char *out, size_t n);
/** Hex dump both record areas ("n"); out must provide n > 0 bytes. */
void storage_hex(const app_t *a, char *out, size_t n);
#endif
