#include "driver/gpio.h"
#include "freertos/FreeRTOS.h"
#include "freertos/queue.h"
#include "app_events.h"
#include "esp_attr.h"

#define ENC_A_PIN  4
#define ENC_B_PIN  5
#define ENC_SW_PIN 6

static QueueHandle_t event_queue;

// Состояние энкодера
static volatile int enc_counter = 0;
static int last_enc_state = 0;
static uint32_t last_btn_time = 0;

// Таблица состояний (квадратурное декодирование)
static const int8_t enc_states[] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};

// Обработчик прерывания для A и B
static void IRAM_ATTR encoder_isr_handler(void* arg) {
    uint32_t gpio_num = (uint32_t)arg;
    int current_state = (gpio_get_level(ENC_A_PIN) << 1) | gpio_get_level(ENC_B_PIN);
    int8_t dir = enc_states[(last_enc_state << 2) | current_state];
    last_enc_state = current_state;

    if (dir != 0) {
        app_event_t ev = { .type = (dir > 0) ? EV_ENC_RIGHT : EV_ENC_LEFT, .value = 1 };
        xQueueSendFromISR(event_queue, &ev, NULL);
    }
}

void encoder_init_static(QueueHandle_t queue) {
    event_queue = queue;
    
    gpio_config_t io_conf = {
        .pin_bit_mask = (1ULL << ENC_A_PIN) | (1ULL << ENC_B_PIN) | (1ULL << ENC_SW_PIN),
        .mode = GPIO_MODE_INPUT,
        .pull_up_en = GPIO_PULLUP_ENABLE,
        .intr_type = GPIO_INTR_ANYEDGE, // Прерывание по фронту
    };
    gpio_config(&io_conf);

    gpio_install_isr_service(0);
    gpio_isr_handler_add(ENC_A_PIN, encoder_isr_handler, (void*)ENC_A_PIN);
    gpio_isr_handler_add(ENC_B_PIN, encoder_isr_handler, (void*)ENC_B_PIN);
}

// Кнопку энкодера обрабатываем в задаче (антидребезг)
void encoder_update_task(void) {
    static int last_btn = 1;
    int current_btn = gpio_get_level(ENC_SW_PIN);
    
    if (current_btn == 0 && last_btn == 1) {
        uint32_t now = xTaskGetTickCount();
        if (now - last_btn_time > pdMS_TO_TICKS(50)) {
            app_event_t ev = { .type = EV_ENC_CLICK };
            xQueueSend(event_queue, &ev, 0);
            last_btn_time = now;
        }
    }
    last_btn = current_btn;
}