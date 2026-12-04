#ifndef BUTTONS_H
#define BUTTONS_H

#include <stdbool.h>

typedef enum {
    BTN_PLAY = 0,    // GPIO7
    BTN_GENERATE,    // GPIO15
    BTN_MENU,        // GPIO16
    BTN_COUNT
} button_id_t;

void buttons_init(void);
void buttons_update(void);
bool buttons_pressed(button_id_t btn);

#endif