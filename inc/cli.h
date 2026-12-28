/**
 * @file  cli.h
 * Text command interface, used by the UART console and the PC simulator.
 */
#ifndef CLI_H
#define CLI_H
#include <stddef.h>
#include "app.h"
/* Runs one command line and writes the reply to out. */
void cli_exec(app_t *a, const char *line, char *out, size_t n);
#endif
