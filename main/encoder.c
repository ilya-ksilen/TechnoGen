#include "encoder.h"
#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

#define ENC_A_PIN  4
#define ENC_B_PIN  5
#define ENC_SW_PIN 6

static const int8_t enc_states[] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
static uint8_t old_AB = 3; 
static int accumulated_delta = 0;
static int accumulated_clicks = 0;

static bool btn_is_down = false;
static uint32_t btn_press_time = 0;
static bool long_press_fired = false;
static btn_event_t current_event = BTN_NONE;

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
        dir = -dir; 
        accumulated_delta += dir;
        if (accumulated_delta >= 2) { accumulated_clicks++; accumulated_delta = 0; }
        else if (accumulated_delta <= -2) { accumulated_clicks--; accumulated_delta = 0; }
    }

    // 2. Обработка кнопки (клик и удержание)
    int current_btn = gpio_get_level(ENC_SW_PIN);
    
    if (current_btn == 0 && !btn_is_down) {
        btn_is_down = true;
        btn_press_time = xTaskGetTickCount();
        long_press_fired = false;
    } else if (current_btn == 1 && btn_is_down) {
        btn_is_down = false;
        if (!long_press_fired) {
            current_event = BTN_CLICK; // Был короткий клик
        }
    }
    
    // Проверка на долгое нажатие (700 мс)
    if (btn_is_down && !long_press_fired && (xTaskGetTickCount() - btn_press_time > pdMS_TO_TICKS(700))) {
        current_event = BTN_LONG_PRESS;
        long_press_fired = true; 
    }
}

int encoder_get_delta(void) {
    int clicks = accumulated_clicks;
    accumulated_clicks = 0;
    return clicks;
}

btn_event_t encoder_get_button_event(void) {
    btn_event_t ev = current_event;
    current_event = BTN_NONE;
    return ev;
}