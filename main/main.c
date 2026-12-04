#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "freertos/queue.h"
#include "esp_log.h"
#include "pattern_generator.h"
#include "midi_out.h"
#include "display.h"
#include "encoder.h"
#include "buttons.h"
#include "app_events.h"
#include "driver/gpio.h"

#define LED_BPM_PIN 13

// 1 = раз в 512 шагов печатать фактический интервал шага (диагностика тайминга)
#define TIMING_LOG 1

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
// Undo удалённых нот - СВОЙ для каждого шага (раньше был один общий backup_note,
// из-за чего правка ноты на другом шаге затирала бэкап и вернуть ноту было нельзя).
static int8_t s_deleted_note[MAX_PATTERN_STEPS];

static void clear_deleted_notes(void) {
    for (int i = 0; i < MAX_PATTERN_STEPS; i++) s_deleted_note[i] = -1;
}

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

// --- Статическое выделение памяти (без heap, по ТЗ) ---
// Стеки, TCB и мьютекс лежат в .bss и известны на этапе компиляции.
// ВАЖНО: ESP-IDF считает ulStackDepth В БАЙТАХ (проверено на железе: 1024 -> 1 KB -> overflow).
#define TASK_STACK_BYTES 4096             // 4 KB на задачу - столько же, сколько было у xTaskCreate

static StaticTask_t s_midi_tcb, s_display_tcb, s_input_tcb, s_ui_tcb;
static StackType_t  s_midi_stack[TASK_STACK_BYTES / sizeof(StackType_t)];    // 1024 слова = 4 KB
static StackType_t  s_display_stack[TASK_STACK_BYTES / sizeof(StackType_t)];
static StackType_t  s_input_stack[TASK_STACK_BYTES / sizeof(StackType_t)];
static StackType_t  s_ui_stack[TASK_STACK_BYTES / sizeof(StackType_t)];

static StaticSemaphore_t s_pat_mutex_buf;

static TaskHandle_t s_midi_task = NULL;
static TaskHandle_t s_display_task = NULL;
static TaskHandle_t s_input_task = NULL;
static TaskHandle_t s_ui_task = NULL;

// --- Очередь событий ввода (input_task -> ui_task) ---
#define EVT_QUEUE_LEN 16
static StaticQueue_t s_evt_queue_buf;
static uint8_t       s_evt_queue_storage[EVT_QUEUE_LEN * sizeof(app_event_t)];
static QueueHandle_t s_evt_queue = NULL;

// Положить событие в очередь, не блокируя опрос ввода
static void post_event(event_type_t type, int32_t value) {
    if (s_evt_queue == NULL) return;
    app_event_t ev = { .type = type, .value = value };
    xQueueSend(s_evt_queue, &ev, 0);   // при переполнении событие теряем, но опрос не тормозим
}

void midi_task(void *pvParameters) {
    int8_t last_note = -1;
    TickType_t wake = xTaskGetTickCount();  // абсолютная точка расписания
    bool resync = true;                     // true = выровнять сетку от текущего момента
    uint32_t step_rem = 0;                  // остаток дробной части длительности шага
    uint32_t beat_step = 0;                 // сквозной счетчик шагов для сетки LED
    uint8_t  last_bpm = 0;                  // для сброса остатка при смене BPM
#if TIMING_LOG
    uint32_t dbg_steps = 0;                 // счетчик шагов для замера интервала
    TickType_t dbg_t0 = 0;                  // момент начала замера
#endif

    while (1) {
        if (!g_is_playing) {
            if (last_note != -1) { midi_send_note_off((uint8_t)last_note); last_note = -1; }
            g_current_step = -1;
            gpio_set_level(LED_BPM_PIN, 0); // Гасим светодиод на паузе
            resync = true;                  // после паузы начинаем с чистого листа
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        // vTaskDelayUntil работает от АБСОЛЮТНОГО времени, поэтому на старте
        // и после паузы выравниваем точку отсчета, иначе ядро попытается
        // "догнать" расписание пачкой мгновенных шагов.
        if (resync) {
            wake = xTaskGetTickCount();
            resync = false;
            step_rem = 0;
            beat_step = 0;
            last_bpm = 0;
#if TIMING_LOG
            dbg_steps = 0;
#endif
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

            // Точная длительность шага в тиках: 60*HZ/(bpm*4).
            // Остаток от деления переносим на следующие шаги, иначе темп систематически
            // уплывает: при 130 BPM 115 тиков вместо 115.38 давало ~200 мс за минуту.
            if (bpm < 30) bpm = 30;                 // защита от деления на 0
            if (bpm != last_bpm) { last_bpm = bpm; step_rem = 0; }

            uint32_t den = (uint32_t)bpm * 4u;
            uint32_t num = 60u * (uint32_t)configTICK_RATE_HZ + step_rem;
            TickType_t step_ticks = (TickType_t)(num / den);
            step_rem = num % den;
            if (step_ticks < 2) step_ticks = 2;

            // Если отстали больше чем на 4 шага (задачу надолго заблокировали),
            // не "догоняем" пачкой нот - просто заново выравниваем расписание.
            TickType_t now = xTaskGetTickCount();
            if ((now - wake) > step_ticks * 4) wake = now;

            if (last_note != -1) midi_send_note_off((uint8_t)last_note);
            if (note != -1) {
                midi_send_note_on((uint8_t)note, 100);
                last_note = note;
            }

            // --- СВЕТОДИОД: вспышка на 50% шага, сетка не зависит от длины паттерна ---
            if ((beat_step % 4) == 0) {              // каждая 4-я шестнадцатая = доля
                TickType_t on_ticks  = step_ticks / 2;        // половину шага LED горит
                TickType_t off_ticks = step_ticks - on_ticks; // половину - погашен

                gpio_set_level(LED_BPM_PIN, 1);
                vTaskDelayUntil(&wake, on_ticks);        // ждем до середины шага
                gpio_set_level(LED_BPM_PIN, 0);
                vTaskDelayUntil(&wake, off_ticks);       // и до конца шага
            } else {
                // Обычный шаг, светодиод не трогаем
                vTaskDelayUntil(&wake, step_ticks);
            }
            beat_step++;                             // сквозной счетчик шагов

#if TIMING_LOG
            // Фактический интервал шага: 512 шагов ~ минута при 130 BPM.
            // Цель = 60000000 / (bpm*4) мкс на шаг. Если факт совпадает - тайминг точный.
            if (dbg_steps == 0) dbg_t0 = xTaskGetTickCount();
            dbg_steps++;
            if (dbg_steps >= 512) {
                TickType_t dt = xTaskGetTickCount() - dbg_t0;
                // dbg_t0 снят в конце 1-го шага, dt - в конце 512-го => интервалов 511
                uint32_t us_per_step = (uint32_t)(((uint64_t)dt * 1000000ULL) /
                                      ((uint64_t)configTICK_RATE_HZ * (dbg_steps - 1)));
                uint32_t us_target = 60000000u / ((uint32_t)last_bpm * 4u);
                ESP_LOGI(TAG, "TIMING: %u шагов за %u тиков -> %u мкс/шаг (цель %u), HZ=%d, bpm=%d",
                         (unsigned)dbg_steps, (unsigned)dt, (unsigned)us_per_step,
                         (unsigned)us_target, (int)configTICK_RATE_HZ, (int)last_bpm);
                dbg_steps = 0;
            }
#endif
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
    clear_deleted_notes();   // новый паттерн - старое undo неактуально
    pat_unlock();
}

void edit_note(int delta) {
    int8_t new_note = -1;

    pat_lock();
    if (g_selected_step < s_pattern.length) {
        int8_t *note = &s_pattern.notes[g_selected_step];
        int8_t before = *note;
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
        // Undo сбрасываем ТОЛЬКО если нота реально изменилась.
        // На пустом шаге вращение "вниз" ничего не делает - бэкап должен остаться.
        if (*note != before) s_deleted_note[g_selected_step] = -1;
        new_note = *note;
    }
    pat_unlock();

    ESP_LOGI(TAG, "EDIT step=%d note=%d", g_selected_step, new_note);
}

/* ==================== ЛОГИКА UI (потребитель событий) ==================== */

// Вращение энкодера: в меню листаем ячейки/меняем значения, иначе шаги или ноты
static void ui_on_delta(int delta) {
    if (g_menu_active) {
        // В меню инвертируем направление, как и в остальных режимах
        if (g_menu_edit) {
            menu_change_value(-delta);   // меняем значение выбранного параметра
        } else {
            g_menu_sel = wrap_int(g_menu_sel - delta, 0, MENU_CELLS - 1); // листаем ячейки
        }
        return;
    }

    if (g_edit_mode) {
        edit_note(-delta);               // правим ноту на лету, в том числе во время игры
    } else {
        g_selected_step -= delta;
        if (g_selected_step < 0) g_selected_step = s_pattern.length - 1;
        if (g_selected_step >= s_pattern.length) g_selected_step = 0;
    }
}

// Короткий клик энкодером
static void ui_on_click(void) {
    if (g_menu_active) {
        g_menu_edit = !g_menu_edit;      // вход/выход из редактирования параметра
        ESP_LOGI(TAG, "MENU %s", g_menu_edit ? "EDIT" : "SELECT");
    } else {
        g_edit_mode = !g_edit_mode;      // вход/выход из правки нот, паттерн НЕ останавливаем
        ESP_LOGI(TAG, "ENC CLICK (%s)", g_edit_mode ? "EDIT" : "NORMAL");
    }
}

// Долгое нажатие энкодером
static void ui_on_long_press(void) {
    if (g_menu_active) return;           // в меню игнорируем

    if (!g_edit_mode) {                  // вне EDIT - play/stop
        g_is_playing = !g_is_playing;
        ESP_LOGI(TAG, "ENC LONG PRESS (play=%d)", (int)g_is_playing);
        return;
    }

    // В режиме EDIT: удалить ноту / вернуть удаленную
    bool deleted = false, restored = false;
    int  step = g_selected_step;
    int8_t del_note = -1, res_note = -1;

    pat_lock();
    if (step < s_pattern.length) {
        int8_t *note = &s_pattern.notes[step];
        if (*note != -1) {
            s_deleted_note[step] = *note;
            del_note = *note;
            *note = -1;
            deleted = true;
        } else if (s_deleted_note[step] != -1) {
            *note = s_deleted_note[step];
            res_note = *note;
            s_deleted_note[step] = -1;
            restored = true;
        }
    }
    pat_unlock();

    if (deleted)       ESP_LOGI(TAG, "ENC LONG: шаг %d - удалена нота %d", step, del_note);
    else if (restored) ESP_LOGI(TAG, "ENC LONG: шаг %d - возвращена нота %d", step, res_note);
    else               ESP_LOGI(TAG, "ENC LONG: шаг %d - пусто, нечего восстанавливать", step);
}

// Задача-потребитель: разбирает очередь событий и меняет состояние устройства
void ui_task(void *pvParameters) {
    app_event_t ev;
    while (1) {
        if (xQueueReceive(s_evt_queue, &ev, portMAX_DELAY) != pdTRUE) continue;

        switch (ev.type) {
        case EV_ENC_LEFT:
        case EV_ENC_RIGHT: {
            int delta = (ev.type == EV_ENC_RIGHT) ? (int)ev.value : -(int)ev.value;
            if (delta != 0) ui_on_delta(delta);
            break;
        }
        case EV_ENC_CLICK:  ui_on_click();      break;
        case EV_ENC_LONG:   ui_on_long_press();  break;

        case EV_BTN_PLAY:
            ESP_LOGI(TAG, ">>> [GPIO 7] PLAY/STOP");
            g_edit_mode = false;
            g_is_playing = !g_is_playing;
            break;

        case EV_BTN_GENERATE:
            ESP_LOGI(TAG, ">>> [GPIO 15] GENERATE");
            regenerate_pattern(); // перегенерация строго по настройкам из меню
            break;

        case EV_BTN_MENU:   // кнопка MENU (GPIO16)
            g_menu_active = !g_menu_active;
            g_menu_edit = false;
            if (g_menu_active) g_edit_mode = false; // выходим из правки нот
            ESP_LOGI(TAG, ">>> [GPIO 16] MENU %s", g_menu_active ? "ON" : "OFF");
            break;

        default:
            break;
        }
    }
}

/* ==================== ВВОД (производитель событий) ==================== */

void input_task(void *pvParameters) {
    TickType_t t_start = xTaskGetTickCount();
    bool stack_logged = false;

    while (1) {
        encoder_update();
        buttons_update();

        // Один раз через 3 секунды печатаем свободный стек всех задач
        if (!stack_logged && (xTaskGetTickCount() - t_start) > pdMS_TO_TICKS(3000)) {
            ESP_LOGI(TAG, "Стек свободно (байт): midi=%u display=%u ui=%u input=%u",
                     (unsigned)uxTaskGetStackHighWaterMark(s_midi_task),
                     (unsigned)uxTaskGetStackHighWaterMark(s_display_task),
                     (unsigned)uxTaskGetStackHighWaterMark(s_ui_task),
                     (unsigned)uxTaskGetStackHighWaterMark(s_input_task));
            stack_logged = true;
        }

        // --- ЭНКОДЕР -> события в очередь ---
        btn_event_t ev = encoder_get_button_event();
        if (ev == BTN_CLICK)           post_event(EV_ENC_CLICK, 0);
        else if (ev == BTN_LONG_PRESS) post_event(EV_ENC_LONG, 0);

        int delta = encoder_get_delta();
        if (delta > 0)      post_event(EV_ENC_RIGHT, delta);
        else if (delta < 0) post_event(EV_ENC_LEFT, -delta);

        // --- ФИЗИЧЕСКИЕ КНОПКИ -> события в очередь ---
        if (buttons_pressed(BTN_PLAY))     post_event(EV_BTN_PLAY, 0);
        if (buttons_pressed(BTN_GENERATE)) post_event(EV_BTN_GENERATE, 0);
        if (buttons_pressed(BTN_MENU))     post_event(EV_BTN_MENU, 0);

        vTaskDelay(pdMS_TO_TICKS(10)); 
    }
}

void app_main(void) {
    midi_out_init();
    display_init();
    encoder_init();
    buttons_init();

    // Мьютекс создаем статически: буфер s_pat_mutex_buf лежит в .bss, heap не используется
    s_pat_mutex = xSemaphoreCreateMutexStatic(&s_pat_mutex_buf);
    if (s_pat_mutex == NULL) ESP_LOGE(TAG, "Не удалось создать мьютекс паттерна!");

    // Очередь событий ввода создаем статически (storage и struct в .bss)
    s_evt_queue = xQueueCreateStatic(EVT_QUEUE_LEN, sizeof(app_event_t),
                                     s_evt_queue_storage, &s_evt_queue_buf);
    if (s_evt_queue == NULL) ESP_LOGE(TAG, "Не удалось создать очередь событий!");

    gpio_config_t led_conf = {
        .pin_bit_mask = (1ULL << LED_BPM_PIN),
        .mode = GPIO_MODE_OUTPUT,
        .pull_up_en = GPIO_PULLUP_DISABLE,
        .pull_down_en = GPIO_PULLDOWN_DISABLE,
        .intr_type = GPIO_INTR_DISABLE,
    };
    gpio_config(&led_conf);

    regenerate_pattern();

    // Задачи создаем статически (стеки и TCB выделены выше, heap не используется).
    // Размер стека передаем в БАЙТАХ (sizeof массива), как и требует ESP-IDF.
    // Приоритеты: плеер > UI > опрос ввода > дисплей.
    s_midi_task = xTaskCreateStatic(midi_task, "midi_task", sizeof(s_midi_stack),
                                    NULL, 10, s_midi_stack, &s_midi_tcb);
    s_ui_task = xTaskCreateStatic(ui_task, "ui_task", sizeof(s_ui_stack),
                                  NULL, 8, s_ui_stack, &s_ui_tcb);
    s_input_task = xTaskCreateStatic(input_task, "input_task", sizeof(s_input_stack),
                                     NULL, 6, s_input_stack, &s_input_tcb);
    s_display_task = xTaskCreateStatic(display_task, "display_task", sizeof(s_display_stack),
                                       NULL, 5, s_display_stack, &s_display_tcb);

    if (!s_midi_task || !s_ui_task || !s_input_task || !s_display_task) {
        ESP_LOGE(TAG, "Не удалось создать задачи (static): midi=%p ui=%p input=%p disp=%p",
                 s_midi_task, s_ui_task, s_input_task, s_display_task);
    }
}