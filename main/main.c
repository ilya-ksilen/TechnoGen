#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "pattern_generator.h"
#include "midi_out.h"
#include "display.h"
#include "encoder.h"

static const char *TAG = "MAIN";
static pattern_t s_pattern;

static volatile int g_current_step = 0;
static volatile int g_selected_step = 0;
static volatile bool g_is_playing = false; // Флаг воспроизведения

// Задача 1: Плеер
void midi_task(void *pvParameters) {
    const uint32_t step_ms = 60000u / (uint32_t)s_pattern.bpm / 4u;
    int8_t last_note = -1;

    while (1) {
        // Если стоим на паузе — выключаем ноту и ждем
        if (!g_is_playing) {
            if (last_note != -1) {
                midi_send_note_off((uint8_t)last_note);
                last_note = -1;
            }
            g_current_step = -1; // Скрываем желтый квадрат
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        for (uint8_t i = 0; i < s_pattern.length; i++) {
            if (!g_is_playing) break; // Проверка на нажатие СТОП

            g_current_step = i;

            if (last_note != -1) midi_send_note_off((uint8_t)last_note);
            
            if (s_pattern.notes[i] != -1) {
                midi_send_note_on((uint8_t)s_pattern.notes[i], 100);
                last_note = s_pattern.notes[i];
            }
            
            // Ждем ровно step_ms, но проверяем флаг каждые 10 мс
            uint32_t wait_ms = step_ms;
            while (wait_ms > 0 && g_is_playing) {
                vTaskDelay(pdMS_TO_TICKS(10));
                wait_ms -= 10;
            }
        }
        if (last_note != -1) {
            midi_send_note_off((uint8_t)last_note);
            last_note = -1;
        }
    }
}

// Задача 2: Отрисовка UI
void display_task(void *pvParameters) {
    while (1) {
        display_draw_pattern(&s_pattern, g_current_step, g_selected_step);
        vTaskDelay(pdMS_TO_TICKS(33)); 
    }
}

// Задача 3: Опрос энкодера
void input_task(void *pvParameters) {
    while (1) {
        encoder_update();
        
        int delta = encoder_get_delta();
        if (delta != 0) {
            g_selected_step += delta;
            if (g_selected_step < 0) g_selected_step = 15;
            if (g_selected_step > 15) g_selected_step = 0;
            ESP_LOGI(TAG, "Выбран шаг: %d", g_selected_step);
        }

        if (encoder_button_pressed()) {
            // Переключаем Play/Stop
            g_is_playing = !g_is_playing;
            ESP_LOGI(TAG, "PLAY: %s", g_is_playing ? "ON" : "OFF");
        }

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

    xTaskCreate(midi_task, "midi_task", 4096, NULL, 10, NULL);
    xTaskCreate(display_task, "display_task", 4096, NULL, 5, NULL);
    xTaskCreate(input_task, "input_task", 4096, NULL, 8, NULL); 
}