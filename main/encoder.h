#ifndef ENCODER_H
#define ENCODER_H

#include <stdbool.h>

void encoder_init(void);
void encoder_update(void);
int encoder_get_delta(void);
bool encoder_button_pressed(void);

#endif