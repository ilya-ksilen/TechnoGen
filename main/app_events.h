#ifndef APP_EVENTS_H
#define APP_EVENTS_H

#include <stdint.h>
#include "pattern_generator.h"

// Типы событий от пользователя
typedef enum {
    EV_NONE = 0,
    EV_ENC_LEFT,
    EV_ENC_RIGHT,
    EV_ENC_CLICK,
    EV_ENC_LONG,
    EV_BTN_PLAY,
    EV_BTN_GENERATE,
    EV_BTN_MODE,
    EV_BTN_GENRE,
    EV_BTN_ROOT,
    EV_BTN_SCALE,
    EV_BTN_DELETE
} event_type_t;

// Элемент очереди
typedef struct {
    event_type_t type;
    int32_t value; // Запас на будущее (например, скорость вращения)
} app_event_t;

// Глобальное состояние устройства (защищено мьютексом)
typedef struct {
    pattern_t pattern;
    int selected_step;
    int current_step;
    bool is_playing;
    bool edit_mode;
} device_state_t;

#endif