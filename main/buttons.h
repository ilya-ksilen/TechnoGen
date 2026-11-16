#ifndef BUTTONS_H
#define BUTTONS_H

#include <stdbool.h>

typedef enum {
    BTN_PLAY = 0,
    BTN_GENERATE,
    BTN_MODE,
    BTN_GENRE,
    BTN_ROOT,
    BTN_SCALE,
    BTN_DELETE,
    BTN_COUNT
} button_id_t;

void buttons_init(void);
void buttons_update(void);
bool buttons_pressed(button_id_t btn);

#endif