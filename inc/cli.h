/**
 * @file  cli.h
 * Text command interface, used by the UART console and the PC simulator.
 */
#ifndef CLI_H
#define CLI_H
#include <stddef.h>
#include "app.h"
#define CLI_STREAM_INTERVAL_MS 250u
/** Run one CR/LF-free command. out must provide n > 0 bytes for the reply. */
void cli_exec(app_t *a, const char *line, char *out, size_t n);
/** Write a due report; out must provide n > 0 bytes. @return true if written. */
bool cli_stream_poll(app_t *a, char *out, size_t n);
/** As above, with a caller-specified periodic interval; raw remains per sample. */
bool cli_stream_poll_interval(app_t *a, char *out, size_t n, uint32_t interval_ms);
#endif
