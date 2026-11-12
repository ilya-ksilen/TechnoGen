#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "pattern_generator.h"
#include "midi_out.h"
#include "display.h"
#include "encoder.h" // Подключаем энкодер

static const char *TAG = "MAIN";
static pattern_t s_pattern;

static volatile int g_current_step = 0;  // Текущий играющий шаг
static volatile int g_selected_step = 0; // Шаг, выбранный энкодером

// Задача 1: Плеер
void midi_task(void *pvParameters) {
    const uint32_t step_ms = 60000u / (uint32_t)s_pattern.bpm / 4u;
    int8_t last_note = -1;

    while (1) {
        for (uint8_t i = 0; i < s_pattern.length; i++) {
            g_current_step = i;

            if (last_note != -1) midi_send_note_off((uint8_t)last_note);
            
            if (s_pattern.notes[i] != -1) {
                midi_send_note_on((uint8_t)s_pattern.notes[i], 100);
                last_note = s_pattern.notes[i];
            }
            
            vTaskDelay(pdMS_TO_TICKS(step_ms));
        }
        if (last_note != -1) midi_send_note_off((uint8_t)last_note);
    }
}

// Задача 2: Отрисовка UI
void display_task(void *pvParameters) {
    while (1) {
        // Передаем текущий играющий и выбранный шаги
        display_draw_pattern(&s_pattern, g_current_step, g_selected_step);
        vTaskDelay(pdMS_TO_TICKS(33)); 
    }
}

// Задача 3: Опрос энкодера
void input_task(void *pvParameters) {
    while (1) {
        encoder_update(); // Быстрый опрос пинов
        
        int delta = encoder_get_delta();
        if (delta != 0) {
            g_selected_step += delta;
            if (g_selected_step < 0) g_selected_step = 15;
            if (g_selected_step > 15) g_selected_step = 0;
            ESP_LOGI(TAG, "Выбран шаг: %d", g_selected_step);
        }

        if (encoder_button_pressed()) {
            ESP_LOGI(TAG, "Генерируем новый паттерн!");
            // Генерируем ЗДЕСЬ, но задача input_task теперь не будет вешать систему, 
            // так как мы убрали частые вызовы из-за дребезга.
            pattern_generate(&s_pattern); 
            g_selected_step = 0; 
        }

        // ВАЖНО: Даем процессору "подышать", чтобы не сработал Watchdog
        vTaskDelay(pdMS_TO_TICKS(10)); 
    }
}


void app_main(void)
{
    midi_out_init();
    display_init();
    encoder_init();

    pattern_init(&s_pattern, SUBGENRE_DETROIT_BASS, 36, 130, 16);
    pattern_generate_seeded(&s_pattern, 42);

    // Создаем задачи
    xTaskCreate(midi_task, "midi_task", 4096, NULL, 10, NULL);
    xTaskCreate(display_task, "display_task", 4096, NULL, 5, NULL);
    xTaskCreate(input_task, "input_task", 4096, NULL, 8, NULL); // Приоритет выше, чем у дисплея
}