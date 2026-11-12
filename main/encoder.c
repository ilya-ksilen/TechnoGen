#include "encoder.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

// Если энкодер крутится наоборот, просто поменяй пины местами:
#define ENC_A_PIN  5  // Был 4
#define ENC_B_PIN  4  // Был 5
#define ENC_SW_PIN 6

// Таблица состояний для квадратурного энкодера (защита от дребезга)
static const int8_t enc_states[] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
static uint8_t old_AB = 3; // Начальное состояние 11 (оба пина подтянуты)
static int accumulated_delta = 0;
static int accumulated_clicks = 0;

static int last_button_state = 1;
static uint32_t last_button_time = 0;
static bool button_pressed_flag = false;

void encoder_init(void) {
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << ENC_A_PIN) | (1ULL << ENC_B_PIN) | (1ULL << ENC_SW_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&io_conf);
    old_AB = (gpio_get_level(ENC_A_PIN) << 1) | gpio_get_level(ENC_B_PIN);
}

void encoder_update(void) {
    // 1. Обработка вращения
    uint8_t current_AB = (gpio_get_level(ENC_A_PIN) << 1) | gpio_get_level(ENC_B_PIN);
    old_AB <<= 2;
    old_AB |= current_AB;
    int8_t dir = enc_states[(old_AB & 0x0f)];
    
    if (dir != 0) {
        accumulated_delta += dir;
        // Один "щелчок" энкодера = 4 изменения состояний
        if (accumulated_delta >= 4) {
            accumulated_clicks++;
            accumulated_delta = 0;
        } else if (accumulated_delta <= -4) {
            accumulated_clicks--;
            accumulated_delta = 0;
        }
    }

    // 2. Обработка кнопки с жестким антидребезгом
    int current_button = gpio_get_level(ENC_SW_PIN);
    if (current_button == 0 && last_button_state == 1) {
        uint32_t now = xTaskGetTickCount();
        if (now - last_button_time > pdMS_TO_TICKS(150)) { // 150 мс — защита от двойного нажатия
            button_pressed_flag = true;
            last_button_time = now;
        }
    }
    last_button_state = current_button;
}

int encoder_get_delta(void) {
    int clicks = accumulated_clicks;
    accumulated_clicks = 0;
    return clicks;
}

bool encoder_button_pressed(void) {
    if (button_pressed_flag) {
        button_pressed_flag = false;
        return true;
    }
    return false;
}