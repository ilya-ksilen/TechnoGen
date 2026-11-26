#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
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

// --- Настройки, которые редактируются в меню ---
static int current_genre_idx = 0;  // 0=Detroit, 1=Industrial
static int current_mode_idx  = 0;  // 0=Bass, 1=Lead
static int current_root_idx  = 0;  // 0=C, 1=C#...
static int current_scale_idx = SCALE_MINOR; // 0=MAJ, 1=MIN, 2=DOR, 3=FRG
static int current_bpm       = 130;         // 60..180
static int current_len       = 16;          // 4..64
static int8_t backup_note = -1;   // Для функции Undo (возврат ноты)

// --- Состояние меню настроек (ячейки: MOD, GEN, KEY, SCL, BPM, LEN) ---
#define MENU_CELLS 6
static volatile bool g_menu_active = false; // меню открыто
static volatile bool g_menu_edit   = false; // редактируем значение выбранной ячейки
static volatile int  g_menu_sel    = 0;     // выбранная ячейка 0..MENU_CELLS-1

// --- Мьютекс защиты s_pattern ---
// Правило: критическая секция должна быть КОРОТКОЙ (копируем нужные поля,
// но никогда не держим блокировку во время SPI-отрисовки или vTaskDelay).
static SemaphoreHandle_t s_pat_mutex = NULL;

static inline void pat_lock(void)   { if (s_pat_mutex) xSemaphoreTake(s_pat_mutex, portMAX_DELAY); }
static inline void pat_unlock(void) { if (s_pat_mutex) xSemaphoreGive(s_pat_mutex); }

void midi_task(void *pvParameters) {
    int8_t last_note = -1;

    while (1) {
        if (!g_is_playing) {
            if (last_note != -1) { midi_send_note_off((uint8_t)last_note); last_note = -1; }
            g_current_step = -1;
            gpio_set_level(LED_BPM_PIN, 0); // Гасим светодиод на паузе
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        for (uint8_t i = 0; i < MAX_PATTERN_STEPS; i++) {
            if (!g_is_playing) break;

            // Короткая критическая секция: забираем только нужные поля паттерна
            pat_lock();
            uint8_t len = s_pattern.length;
            uint8_t bpm = s_pattern.bpm;
            int8_t  note = (i < len) ? s_pattern.notes[i] : -1;
            pat_unlock();

            if (i >= len) break;   // конец паттерна (или его укоротили на ходу)

            g_current_step = i;

            // BPM пересчитываем на каждом шаге: изменение BPM в меню применяется сразу
            if (bpm < 30) bpm = 30;                 // защита от деления на 0
            uint32_t step_ms = 60000u / (uint32_t)bpm / 4u;
            if (step_ms < 21) step_ms = 21;

            if (last_note != -1) midi_send_note_off((uint8_t)last_note);
            if (note != -1) {
                midi_send_note_on((uint8_t)note, 100);
                last_note = note;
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
        // Снимок состояния под мьютексом: рисуем по копии, блокировку не держим
        pattern_t snapshot;
        pat_lock();
        snapshot = s_pattern;
        int  sel = g_selected_step;
        bool ed  = g_edit_mode;
        pat_unlock();

        display_set_menu_state(g_menu_sel, g_menu_edit, g_menu_active);
        display_draw_pattern(&snapshot, g_current_step, sel, ed);
        vTaskDelay(pdMS_TO_TICKS(33)); 
    }
}

// Приведение значения в диапазон [lo..hi] по кругу
static int wrap_int(int v, int lo, int hi) {
    int span = hi - lo + 1;
    while (v < lo) v += span;
    while (v > hi) v -= span;
    return v;
}

// Перенос настроек из меню в s_pattern (ноты не трогаем - они обновятся при GENERATE)
static void menu_apply_to_pattern(void) {
    pat_lock();
    if (current_mode_idx == 0) {
        s_pattern.subgenre = (current_genre_idx == 0) ? SUBGENRE_DETROIT_BASS : SUBGENRE_INDUSTRIAL_BASS;
        s_pattern.root_note = (uint8_t)(36 + current_root_idx);
    } else {
        s_pattern.subgenre = (current_genre_idx == 0) ? SUBGENRE_DETROIT_LEAD : SUBGENRE_INDUSTRIAL_LEAD;
        s_pattern.root_note = (uint8_t)(60 + current_root_idx);
    }
    s_pattern.scale  = (scale_type_t)current_scale_idx;
    s_pattern.bpm    = (uint8_t)current_bpm;
    s_pattern.length = (uint8_t)current_len;

    if (g_selected_step >= s_pattern.length) g_selected_step = s_pattern.length - 1;
    if (g_selected_step < 0) g_selected_step = 0;
    pat_unlock();
}

// Изменение значения выбранного параметра на delta кликов энкодера
static void menu_change_value(int delta) {
    int step = (delta > 0) ? 1 : -1;
    switch (g_menu_sel) {
        case 0: current_mode_idx  = wrap_int(current_mode_idx  + step, 0, 1);   break; // Bass/Lead
        case 1: current_genre_idx = wrap_int(current_genre_idx + step, 0, 1);   break; // Detroit/Industrial
        case 2: current_root_idx  = wrap_int(current_root_idx  + step, 0, 11);  break; // C..B
        case 3: current_scale_idx = wrap_int(current_scale_idx + step, 0, 3);   break; // MAJ/MIN/DOR/FRG
        case 4: current_bpm       = wrap_int(current_bpm       + step, 60, 180); break; // BPM
        case 5: current_len       = wrap_int(current_len       + step, 4, 64);   break; // длина 4..64
        default: break;
    }
    menu_apply_to_pattern();
    ESP_LOGI(TAG, "MENU sel=%d mode=%d gen=%d root=%d scale=%d bpm=%d len=%d",
             g_menu_sel, current_mode_idx, current_genre_idx,
             current_root_idx, current_scale_idx, current_bpm, current_len);
}

// Перегенерация паттерна строго по настройкам из меню
void regenerate_pattern(void) {
    subgenre_t sub;
    uint8_t root;
    if (current_mode_idx == 0) { // Bass
        sub  = (current_genre_idx == 0) ? SUBGENRE_DETROIT_BASS : SUBGENRE_INDUSTRIAL_BASS;
        root = (uint8_t)(36 + current_root_idx);
    } else {                      // Lead
        sub  = (current_genre_idx == 0) ? SUBGENRE_DETROIT_LEAD : SUBGENRE_INDUSTRIAL_LEAD;
        root = (uint8_t)(60 + current_root_idx);
    }

    // Генерируем в локальный буфер и публикуем под мьютексом целиком,
    // чтобы другие задачи никогда не увидели полуобновленный паттерн.
    pattern_t tmp;
    pattern_set_forced_scale(current_scale_idx); // лад берем из меню, а не случайный
    pattern_init(&tmp, sub, root, (uint8_t)current_bpm, (uint8_t)current_len);
    pattern_generate(&tmp);

    pat_lock();
    s_pattern = tmp;
    g_selected_step = 0;
    backup_note = -1;
    pat_unlock();
}

void edit_note(int delta) {
    int8_t new_note = -1;

    pat_lock();
    if (g_selected_step < s_pattern.length) {
        int8_t *note = &s_pattern.notes[g_selected_step];
        // Диапазон зависит от режима: бас 24..48, лид 48..84
        int8_t min_note = (current_mode_idx == 0) ? 24 : 48;
        int8_t max_note = (current_mode_idx == 0) ? 48 : 84;

        if (*note == -1) {
            if (delta > 0) *note = (int8_t)s_pattern.root_note;
        } else {
            int8_t next = get_next_scale_note(*note, s_pattern.root_note, s_pattern.scale, delta > 0 ? 1 : -1);
            if (next < min_note) *note = min_note;
            else if (next > max_note) *note = max_note;
            else *note = next;
        }
        backup_note = -1; // Сбрасываем бэкап при ручном изменении
        new_note = *note;
    }
    pat_unlock();

    ESP_LOGI(TAG, "EDIT step=%d note=%d", g_selected_step, new_note);
}

void input_task(void *pvParameters) {
    while (1) {
        encoder_update();
        buttons_update();
        
        // --- ЭНКОДЕР ---
        btn_event_t ev = encoder_get_button_event();
        int delta = encoder_get_delta();

        if (g_menu_active) {
            // ===== РЕЖИМ МЕНЮ =====
            if (ev == BTN_CLICK) {
                g_menu_edit = !g_menu_edit; // вход/выход из редактирования параметра
                ESP_LOGI(TAG, "MENU %s", g_menu_edit ? "EDIT" : "SELECT");
            }
            if (delta != 0) {
                // В меню инвертируем направление, как и в остальных режимах
                if (g_menu_edit) {
                    menu_change_value(-delta);   // меняем значение выбранного параметра
                } else {
                    // листаем ячейки меню
                    g_menu_sel = wrap_int(g_menu_sel - delta, 0, MENU_CELLS - 1);
                }
            }
        } else {
            // ===== РЕЖИМ ИГРЫ / ПРАВКИ НОТ =====
            if (ev == BTN_CLICK) {
                // Вход/выход из правки нот. Паттерн НЕ останавливаем.
                g_edit_mode = !g_edit_mode;
                ESP_LOGI(TAG, "ENC CLICK (%s)", g_edit_mode ? "EDIT" : "NORMAL");
            } else if (ev == BTN_LONG_PRESS) {
                if (g_edit_mode) {
                    // Долгое нажатие в Edit: удалить ноту / вернуть удаленную
                    bool deleted = false, restored = false;
                    pat_lock();
                    if (g_selected_step < s_pattern.length) {
                        int8_t *note = &s_pattern.notes[g_selected_step];
                        if (*note != -1) {
                            backup_note = *note;
                            *note = -1;
                            deleted = true;
                        } else if (backup_note != -1) {
                            *note = backup_note;
                            backup_note = -1;
                            restored = true;
                        }
                    }
                    pat_unlock();
                    if (deleted)  ESP_LOGI(TAG, "ENC LONG: нота удалена");
                    if (restored) ESP_LOGI(TAG, "ENC LONG: нота возвращена");
                } else {
                    g_is_playing = !g_is_playing;
                    ESP_LOGI(TAG, "ENC LONG PRESS");
                }
            }

            if (delta != 0) {
                if (g_edit_mode) {
                    edit_note(-delta);   // правим ноту на лету, в том числе во время игры
                } else {
                    g_selected_step -= delta; 
                    if (g_selected_step < 0) g_selected_step = s_pattern.length - 1;
                    if (g_selected_step >= s_pattern.length) g_selected_step = 0;
                }
            }
        }

        // --- ФИЗИЧЕСКИЕ КНОПКИ ---
        if (buttons_pressed(BTN_PLAY)) {
            ESP_LOGI(TAG, ">>> [GPIO 7] PLAY/STOP");
            g_edit_mode = false;
            g_is_playing = !g_is_playing;
        }
        if (buttons_pressed(BTN_GENERATE)) {
            ESP_LOGI(TAG, ">>> [GPIO 15] GENERATE");
            regenerate_pattern(); // перегенерация строго по настройкам из меню
        }
        if (buttons_pressed(BTN_MODE)) {   // физически это кнопка MENU (GPIO16)
            g_menu_active = !g_menu_active;
            g_menu_edit = false;
            if (g_menu_active) g_edit_mode = false; // выходим из правки нот
            ESP_LOGI(TAG, ">>> [GPIO 16] MENU %s", g_menu_active ? "ON" : "OFF");
        }

        vTaskDelay(pdMS_TO_TICKS(10)); 
    }
}

void app_main(void) {
    midi_out_init();
    display_init();
    encoder_init();
    buttons_init();

    // Мьютекс защиты s_pattern между задачами input / midi / display
    s_pat_mutex = xSemaphoreCreateMutex();
    if (s_pat_mutex == NULL) ESP_LOGE(TAG, "Не удалось создать мьютекс паттерна!");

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