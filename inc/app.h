#ifndef APP_H
#define APP_H
#include "ads1232.h"
#include "scale.h"

typedef struct {
    const ads1232_io_t *io;
    scale_t scale[2];
    int mode;       /* LC_CH1_ONLY, LC_CH2_ONLY, LC_BOTH */
    int ch;         /* channel being converted */
    int discard;
} app_t;

void app_init(app_t *a, const ads1232_io_t *io, int mode);
bool app_set_mode(app_t *a, int mode);
bool app_channel_enabled(const app_t *a, int ch);
void app_poll(app_t *a);   /* call often from the main loop */
#endif
