#ifndef DISPLAY_H
#define DISPLAY_H

#include <stdint.h>
#include <stdbool.h>
#include "pattern_generator.h"

void display_init(void);
void display_draw_pattern(const pattern_t *pat, int playing_step, int selected_step, bool edit_mode);

// Состояние меню настроек (нижняя панель).
// sel      - индекс активной ячейки (0..5): MOD, GEN, KEY, SCL, BPM, LEN
// editing  - true, если значение выбранной ячейки редактируется
// in_menu  - true, если меню открыто (иначе панель рисуется без подсветки)
void display_set_menu_state(int sel, bool editing, bool in_menu);

#endif