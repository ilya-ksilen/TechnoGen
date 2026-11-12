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

static int last_button_state = 1;
static uint32_t last_btn_time = 0;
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
    uint8_t current_AB = (gpio_get_level(ENC_A_PIN) << 1) | gpio_get_level(ENC_B_PIN);
    old_AB <<= 2;
    old_AB |= current_AB;
    int8_t dir = enc_states[(old_AB & 0x0f)];
    
    if (dir != 0) {
        dir = -dir; // Инверсия направления
        accumulated_delta += dir;
        if (accumulated_delta >= 2) { accumulated_clicks++; accumulated_delta = 0; }
        else if (accumulated_delta <= -2) { accumulated_clicks--; accumulated_delta = 0; }
    }

    int current_btn = gpio_get_level(ENC_SW_PIN);
    if (current_btn != last_button_state) {
        uint32_t now = xTaskGetTickCount();
        if (now - last_btn_time > pdMS_TO_TICKS(50)) {
            if (current_btn == 0) button_pressed_flag = true;
            last_btn_time = now;
            last_button_state = current_btn;
        }
    }
}

int encoder_get_delta(void) {
    int clicks = accumulated_clicks;
    accumulated_clicks = 0;
    return -clicks;
}

bool encoder_button_pressed(void) {
    if (button_pressed_flag) {
        button_pressed_flag = false;
        return true;
    }
    return false;
}