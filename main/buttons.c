#include "buttons.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const int button_pins[BTN_COUNT] = {
    [BTN_PLAY]     = 7,
    [BTN_GENERATE] = 15,
    [BTN_MODE]     = 16,
    [BTN_GENRE]    = 18,
    [BTN_ROOT]     = 19,
    [BTN_SCALE]    = 20,
    [BTN_DELETE]   = 21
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
        io_conf.pin_bit_mask |= (1ULL << button_pins[i]);
        last_state[i] = 1; 
        pressed_flag[i] = false;
    }
    gpio_config(&io_conf);
}

void buttons_update(void) {
    uint32_t now = xTaskGetTickCount();
    for (int i = 0; i < BTN_COUNT; i++) {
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