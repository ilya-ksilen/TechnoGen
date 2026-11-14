#ifndef ENCODER_H
#define ENCODER_H

#include <stdbool.h>

typedef enum {
    BTN_NONE = 0,
    BTN_CLICK,
    BTN_LONG_PRESS
} btn_event_t;

void encoder_init(void);
void encoder_update(void);
int encoder_get_delta(void);
btn_event_t encoder_get_button_event(void);

#endif