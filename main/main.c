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
static volatile bool g_is_playing = true; // Плеер запускается сам для теста!
static volatile bool g_edit_mode = false; 

void midi_task(void *pvParameters) {
    const uint32_t step_ms = 60000u / (uint32_t)s_pattern.bpm / 4u;
    int8_t last_note = -1;

    while (1) {
        if (!g_is_playing) {
            if (last_note != -1) { midi_send_note_off((uint8_t)last_note); last_note = -1; }
            g_current_step = -1;
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        for (uint8_t i = 0; i < s_pattern.length; i++) {
            if (!g_is_playing) break;
            g_current_step = i;

            if (last_note != -1) midi_send_note_off((uint8_t)last_note);
            if (s_pattern.notes[i] != -1) {
                midi_send_note_on((uint8_t)s_pattern.notes[i], 100);
                last_note = s_pattern.notes[i];
            }
            
            vTaskDelay(pdMS_TO_TICKS(step_ms));
        }
    }
}

void display_task(void *pvParameters) {
    while (1) {
        display_draw_pattern(&s_pattern, g_current_step, g_selected_step, g_edit_mode);
        vTaskDelay(pdMS_TO_TICKS(33)); 
    }
}

void edit_note(int delta) {
    if (g_selected_step >= s_pattern.length) return;
    
    int8_t *note = &s_pattern.notes[g_selected_step];
    
    if (*note == -1) {
        // Если шаг пустой, то при вращении по часовой ставим корень
        if (delta > 0) *note = s_pattern.root_note;
    } else {
        *note += delta;
        // Если спустились ниже корня, делаем пустой шаг
        if (*note < s_pattern.root_note) {
            *note = -1;
        }
        // Ограничиваем сверху
        if (*note > s_pattern.root_note + 24) {
            *note = s_pattern.root_note + 24;
        }
    }
    ESP_LOGI(TAG, "Шаг %d: нота %d", g_selected_step, *note);
}

void input_task(void *pvParameters) {
    while (1) {
        encoder_update();
        
        btn_event_t ev = encoder_get_button_event();
        
        // КОРОТКОЕ НАЖАТИЕ -> РЕЖИМ EDIT (ставит на паузу)
        if (ev == BTN_CLICK) {
            if (g_edit_mode) {
                g_edit_mode = false; 
            } else {
                g_is_playing = false; // Ставим на паузу
                g_edit_mode = true;
            }
            ESP_LOGI(TAG, "PLAY: %d | EDIT: %d", g_is_playing, g_edit_mode);
        } 
        // ДОЛГОЕ НАЖАТИЕ -> PLAY/STOP
        else if (ev == BTN_LONG_PRESS) {
            g_edit_mode = false; // Выходим из редактирования
            g_is_playing = !g_is_playing;
            ESP_LOGI(TAG, "PLAY: %d", g_is_playing);
        }

                // 2. Обработка вращения
        int delta = encoder_get_delta();
        if (delta != 0) {
            if (g_edit_mode && !g_is_playing) {
                edit_note(-delta); // <--- ДОБАВЛЕН МИНУС (инверсия для правильного направления)
            } else {
                g_selected_step += delta; // Движение рамки оставляем как есть
                if (g_selected_step < 0) g_selected_step = 15;
                if (g_selected_step > 15) g_selected_step = 0;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10)); 
    }
}

void app_main(void) {
    midi_out_init();
    display_init();
    encoder_init();

    pattern_init(&s_pattern, SUBGENRE_DETROIT_BASS, 36, 130, 16);
    pattern_generate_seeded(&s_pattern, 42);

    xTaskCreate(midi_task, "midi_task", 4096, NULL, 10, NULL);
    xTaskCreate(display_task, "display_task", 4096, NULL, 5, NULL);
    xTaskCreate(input_task, "input_task", 4096, NULL, 8, NULL); 
}