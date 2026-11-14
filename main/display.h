#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdint.h>
#include <stdbool.h>
#include "pattern_generator.h"

void display_init(void);
void display_draw_pattern(const pattern_t *pat, int playing_step, int selected_step, bool edit_mode);

#endif