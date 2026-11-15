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
static volatile bool g_is_playing = true; 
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
    int8_t min_note = 24; // на октаву ниже
    int8_t max_note = 48; // на октаву выше
    
    if (*note == -1) {
        // Из пустоты ставим тонику
        if (delta > 0) *note = s_pattern.root_note;
    } else {
        int8_t next = get_next_scale_note(*note, s_pattern.root_note, s_pattern.scale, delta > 0 ? 1 : -1);
        
        // Просто упираемся в границы, ничего не удаляя
        if (next < min_note) {
            *note = min_note;
        } else if (next > max_note) {
            *note = max_note;
        } else {
            *note = next;
        }
    }
    ESP_LOGI(TAG, "Шаг %d: нота %d", g_selected_step, *note);
}

void input_task(void *pvParameters) {
    while (1) {
        encoder_update();
        
        btn_event_t ev = encoder_get_button_event();
        if (ev == BTN_CLICK) {
            if (g_edit_mode) {
                g_edit_mode = false; 
            } else {
                g_is_playing = false;
                g_edit_mode = true;
            }
            ESP_LOGI(TAG, "PLAY: %d | EDIT: %d", g_is_playing, g_edit_mode);
        } else if (ev == BTN_LONG_PRESS) {
            g_edit_mode = false;
            g_is_playing = !g_is_playing;
            ESP_LOGI(TAG, "PLAY: %d", g_is_playing);
        }

        int delta = encoder_get_delta();
        if (delta != 0) {
            if (g_edit_mode && !g_is_playing) {
                edit_note(-delta); // Инверсия для логики "по часовой = вверх"
            } else {
                g_selected_step -= delta; 
                if (g_selected_step < 0) g_selected_step = s_pattern.length - 1;
                if (g_selected_step >= s_pattern.length) g_selected_step = 0;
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