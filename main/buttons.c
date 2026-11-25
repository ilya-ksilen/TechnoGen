#include "buttons.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// -1 = кнопка физически отсутствует, пин вообще не конфигурируется.
#define BTN_PIN_NONE (-1)

// Новая схема: всего 3 кнопки (PLAY, GENERATE, MENU).
// GPIO18/19/20/21 больше не используются.
// ВАЖНО: на ESP32-S3 GPIO19/GPIO20 - это USB D-/D+, вешать на них кнопки нельзя,
// иначе USB начинает отваливаться/зависать.
// BTN_MODE здесь - физическая кнопка MENU (enum переименуем отдельным шагом).
static const int button_pins[BTN_COUNT] = {
    [BTN_PLAY]     = 7,
    [BTN_GENERATE] = 15,
    [BTN_MODE]     = 16,
    [BTN_GENRE]    = BTN_PIN_NONE,
    [BTN_ROOT]     = BTN_PIN_NONE,
    [BTN_SCALE]    = BTN_PIN_NONE,
    [BTN_DELETE]   = BTN_PIN_NONE
};

static int last_state[BTN_COUNT];
static uint32_t last_time[BTN_COUNT];
static bool pressed_flag[BTN_COUNT];

void buttons_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = 0,
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    
    for (int i = 0; i < BTN_COUNT; i++) {
        last_state[i] = 1; 
        pressed_flag[i] = false;
        if (button_pins[i] == BTN_PIN_NONE) continue; // кнопки нет - пин не трогаем
        io_conf.pin_bit_mask |= (1ULL << button_pins[i]);
    }
    gpio_config(&io_conf);
}

void buttons_update(void) {
    uint32_t now = xTaskGetTickCount();
    for (int i = 0; i < BTN_COUNT; i++) {
        if (button_pins[i] == BTN_PIN_NONE) continue; // неопрашиваемый пин
        int current = gpio_get_level(button_pins[i]);
        if (current == 0 && last_state[i] == 1) {
            if (now - last_time[i] > pdMS_TO_TICKS(50)) { // Антидребезг
                pressed_flag[i] = true;
                last_time[i] = now;
            }
        }
        last_state[i] = current;
    }
}

bool buttons_pressed(button_id_t btn) {
    if (pressed_flag[btn]) {
        pressed_flag[btn] = false;
        return true;
    }
    return false;
}