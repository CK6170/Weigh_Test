/**
 * @file  cli.h
 * Text command interface, used by the UART console and the PC simulator.
 */
#ifndef CLI_H
#define CLI_H
#include <stddef.h>
#include "app.h"
#define CLI_STREAM_INTERVAL_MS 250u
/* Runs one command line and writes the reply to out. */
void cli_exec(app_t *a, const char *line, char *out, size_t n);
/* Writes the next periodic report when due. The output buffer must not be empty. */
bool cli_stream_poll(app_t *a, char *out, size_t n);
#endif
