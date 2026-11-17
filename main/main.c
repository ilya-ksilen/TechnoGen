#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "pattern_generator.h"
#include "midi_out.h"
#include "display.h"
#include "encoder.h"
#include "buttons.h"
#include "driver/gpio.h"

#define LED_BPM_PIN 13

static const char *TAG = "MAIN";
static pattern_t s_pattern;

static volatile int g_current_step = 0;
static volatile int g_selected_step = 0;
static volatile bool g_is_playing = true; 
static volatile bool g_edit_mode = false; 

// Переменные для хранения текущих настроек
static int current_genre_idx = 0; // 0=Detroit, 1=Industrial
static int current_mode_idx = 0;  // 0=Bass, 1=Lead
static int current_root_idx = 0;  // 0=C, 1=C#...
static int8_t backup_note = -1;   // Для функции Undo (возврат ноты)

void midi_task(void *pvParameters) {
    const uint32_t step_ms = 60000u / (uint32_t)s_pattern.bpm / 4u;
    int8_t last_note = -1;

    while (1) {
        if (!g_is_playing) {
            if (last_note != -1) { midi_send_note_off((uint8_t)last_note); last_note = -1; }
            g_current_step = -1;
            gpio_set_level(LED_BPM_PIN, 0); // Гасим светодиод на паузе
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
            
            // --- ЛОГИКА СВЕТОДИОДА ---
            if (i % 4 == 0) { // Если это сильная доля (0, 4, 8, 12...)
                gpio_set_level(LED_BPM_PIN, 1); // Включаем
                vTaskDelay(pdMS_TO_TICKS(20));   // Ждем 20 мс (вспышка)
                gpio_set_level(LED_BPM_PIN, 0); // Выключаем
                // Ждем оставшееся время шага
                vTaskDelay(pdMS_TO_TICKS(step_ms - 20)); 
            } else {
                // Обычный шаг, светодиод не трогаем
                vTaskDelay(pdMS_TO_TICKS(step_ms));
            }
        }
    }
}

void display_task(void *pvParameters) {
    while (1) {
        display_draw_pattern(&s_pattern, g_current_step, g_selected_step, g_edit_mode);
        vTaskDelay(pdMS_TO_TICKS(33)); 
    }
}

// Обновление паттерна при смене жанра, режима или тональности
void regenerate_pattern(void) {
    subgenre_t sub = current_genre_idx == 0 ? SUBGENRE_DETROIT_BASS : SUBGENRE_INDUSTRIAL_BASS;
    uint8_t root = 36 + current_root_idx;
    if (current_mode_idx == 1) { // Lead
        sub = current_genre_idx == 0 ? SUBGENRE_DETROIT_LEAD : SUBGENRE_INDUSTRIAL_LEAD;
        root = 60 + current_root_idx;
    }
    pattern_init(&s_pattern, sub, root, 130, 16);
    pattern_generate(&s_pattern); // Живой рандом
    g_selected_step = 0;
    backup_note = -1;
}

void edit_note(int delta) {
    if (g_selected_step >= s_pattern.length) return;
    
    int8_t *note = &s_pattern.notes[g_selected_step];
    int8_t min_note = 24;
    int8_t max_note = 48;
    
    if (*note == -1) {
        if (delta > 0) *note = s_pattern.root_note;
    } else {
        int8_t next = get_next_scale_note(*note, s_pattern.root_note, s_pattern.scale, delta > 0 ? 1 : -1);
        if (next < min_note) *note = min_note;
        else if (next > max_note) *note = max_note;
        else *note = next;
    }
    backup_note = -1; // Сбрасываем бэкап при ручном изменении
}

void input_task(void *pvParameters) {
    while (1) {
        encoder_update();
        buttons_update();
        
        // --- ЭНКОДЕР ---
        btn_event_t ev = encoder_get_button_event();
        if (ev == BTN_CLICK) {
            g_edit_mode = !g_edit_mode;
            if (g_edit_mode) g_is_playing = false;
            ESP_LOGI(TAG, "ENC CLICK");
        } else if (ev == BTN_LONG_PRESS) {
            g_edit_mode = false;
            g_is_playing = !g_is_playing;
            ESP_LOGI(TAG, "ENC LONG PRESS");
        }

        int delta = encoder_get_delta();
        if (delta != 0) {
            if (g_edit_mode && !g_is_playing) {
                edit_note(-delta);
            } else {
                g_selected_step -= delta; 
                if (g_selected_step < 0) g_selected_step = s_pattern.length - 1;
                if (g_selected_step >= s_pattern.length) g_selected_step = 0;
            }
        }

        // --- ФИЗИЧЕСКИЕ КНОПКИ (с отладочными логами) ---
        if (buttons_pressed(BTN_PLAY)) {
            ESP_LOGI(TAG, ">>> [GPIO 7] PLAY/STOP");
            g_edit_mode = false;
            g_is_playing = !g_is_playing;
        }
        if (buttons_pressed(BTN_GENERATE)) {
            ESP_LOGI(TAG, ">>> [GPIO 15] GENERATE");
            regenerate_pattern();
        }
        if (buttons_pressed(BTN_MODE)) {
            ESP_LOGI(TAG, ">>> [GPIO 16] MODE");
            current_mode_idx = (current_mode_idx + 1) % 2;
            regenerate_pattern();
        }
        if (buttons_pressed(BTN_GENRE)) {
            ESP_LOGI(TAG, ">>> [GPIO 18] GENRE");
            current_genre_idx = (current_genre_idx + 1) % 2;
            regenerate_pattern();
        }
        if (buttons_pressed(BTN_ROOT)) {
            ESP_LOGI(TAG, ">>> [GPIO 19] ROOT");
            // Пока не меняем тональность принудительно, просто перегенерируем
            regenerate_pattern();
        }
        if (buttons_pressed(BTN_SCALE)) {
            ESP_LOGI(TAG, ">>> [GPIO 20] SCALE");
            regenerate_pattern(); 
        }
        if (buttons_pressed(BTN_DELETE) && g_edit_mode && !g_is_playing) {
            int8_t *note = &s_pattern.notes[g_selected_step];
            if (*note != -1) {
                backup_note = *note; 
                *note = -1;          
                ESP_LOGI(TAG, ">>> [GPIO 21] DELETE (Нота удалена)");
            } else if (backup_note != -1) {
                *note = backup_note; 
                ESP_LOGI(TAG, ">>> [GPIO 21] RESTORE (Нота возвращена)");
                backup_note = -1;
            }
        }

        vTaskDelay(pdMS_TO_TICKS(10)); 
    }
}

void app_main(void) {
    midi_out_init();
    display_init();
    encoder_init();
    buttons_init();

    regenerate_pattern(); // Генерируем первый паттерн

    gpio_config_t led_conf = {
        .pin_bit_mask = (1ULL << LED_BPM_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&led_conf);

    regenerate_pattern();

    xTaskCreate(midi_task, "midi_task", 4096, NULL, 10, NULL);
    xTaskCreate(display_task, "display_task", 4096, NULL, 5, NULL);
    xTaskCreate(input_task, "input_task", 4096, NULL, 8, NULL); 
}