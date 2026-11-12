#ifndef ENCODER_H
#define ENCODER_H

#include <stdbool.h>

void encoder_init(void);
void encoder_update(void);
int encoder_get_delta(void);    // Возвращает: -1 (влево), 1 (вправо), 0 (нет движения)
bool encoder_button_pressed(void); // Возвращает true, если кнопку нажали

#endif // ENCODER_H