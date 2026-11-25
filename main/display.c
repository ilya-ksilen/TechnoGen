#include "display.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "st7735.h"
#include "esp_log.h"
#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

static const char *TAG = "DISPLAY";

#define PIN_NUM_MOSI 11
#define PIN_NUM_CLK  12
#define PIN_NUM_CS   10
#define PIN_NUM_DC   9
#define PIN_NUM_RST  8

// ST7735 имеет видеопамять (GRAM) 132x162, а видимая область стекла - 128x160.
// Пишем кадр ЦЕЛИКОМ во весь GRAM: тогда незаписанных "старых" пикселей не остается
// и цветные полосы по краям физически не могут появиться.
#define GRAM_W 132
#define GRAM_H 162

// Логический экран устройства - ландшафт 160x128
#define LOGIC_W 160
#define LOGIC_H 128

// Калибровка положения картинки внутри GRAM.
// 0/0 - штатное положение. Если по краю видна черная кромка, сдвигаем картинку:
// GRAM_SHIFT_X: -4..4, GRAM_SHIFT_Y: -2..2
// GRAM_SHIFT_Y = -1: сдвигает картинку на 1 px влево по виду,
// чтобы правый край рамки выделения не обрезался о край стекла.
#define GRAM_SHIFT_X 0
#define GRAM_SHIFT_Y -1

static lcd_st7735_t *lcd_handle = NULL;
static uint16_t framebuffer[GRAM_W * GRAM_H];

// Цвета Digitakt
#define COLOR_BG          0x0000 // Черный
#define COLOR_TEXT        0xFFE0 // Желтый
#define COLOR_STEP_OFF    0x4208 // Серый пустой
#define COLOR_STEP_NOTE   0xFD20 // Оранжевая нота
#define COLOR_STEP_PLAY   0xF800 // Красный играющий
#define COLOR_SELECT      0xFFFF // Белая рамка
#define COLOR_EDIT        0xF800 // Красный текст
#define COLOR_MENU_SEL    0x001F // Синий фон активной ячейки меню

static inline void draw_pixel_rot(int lx, int ly, uint16_t color) {
    if (lx < 0 || lx >= LOGIC_W || ly < 0 || ly >= LOGIC_H) return;

    // Логика -> адрес GRAM. При ROTATION_0 библиотека ставит MADCTL = MX|MY,
    // поэтому обе оси зеркальны: физический столбец = 131 - px, строка = 161 - py.
    int px = (LOGIC_H - 1) - ly + GRAM_SHIFT_X;
    int py = 2 + lx + GRAM_SHIFT_Y;

    if (px >= 0 && px < GRAM_W && py >= 0 && py < GRAM_H)
        framebuffer[py * GRAM_W + px] = color;
}

static const uint8_t font5x7[][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, {0x00, 0x00, 0x5F, 0x00, 0x00}, {0x00, 0x07, 0x00, 0x07, 0x00}, {0x14, 0x7F, 0x14, 0x7F, 0x14}, {0x24, 0x2A, 0x7F, 0x2A, 0x12}, {0x23, 0x13, 0x08, 0x64, 0x62}, {0x36, 0x49, 0x55, 0x22, 0x50}, {0x00, 0x05, 0x03, 0x00, 0x00}, {0x00, 0x1C, 0x22, 0x41, 0x00}, {0x00, 0x41, 0x22, 0x1C, 0x00}, {0x08, 0x2A, 0x1C, 0x2A, 0x08}, {0x08, 0x08, 0x3E, 0x08, 0x08}, {0x00, 0x50, 0x30, 0x00, 0x00}, {0x08, 0x08, 0x08, 0x08, 0x08}, {0x00, 0x60, 0x60, 0x00, 0x00}, {0x20, 0x10, 0x08, 0x04, 0x02},
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, {0x00, 0x42, 0x7F, 0x40, 0x00}, {0x42, 0x61, 0x51, 0x49, 0x46}, {0x21, 0x41, 0x45, 0x4B, 0x31}, {0x18, 0x14, 0x12, 0x7F, 0x10}, {0x27, 0x45, 0x45, 0x45, 0x39}, {0x3C, 0x4A, 0x49, 0x49, 0x30}, {0x01, 0x71, 0x09, 0x05, 0x03}, {0x36, 0x49, 0x49, 0x49, 0x36}, {0x06, 0x49, 0x49, 0x29, 0x1E}, {0x00, 0x36, 0x36, 0x00, 0x00}, {0x00, 0x56, 0x36, 0x00, 0x00}, {0x08, 0x14, 0x22, 0x41, 0x00}, {0x14, 0x14, 0x14, 0x14, 0x14}, {0x00, 0x41, 0x22, 0x14, 0x08}, {0x02, 0x01, 0x51, 0x09, 0x06}, {0x32, 0x49, 0x79, 0x41, 0x3E},
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, {0x7F, 0x49, 0x49, 0x49, 0x36}, {0x3E, 0x41, 0x41, 0x41, 0x22}, {0x7F, 0x41, 0x41, 0x22, 0x1C}, {0x7F, 0x49, 0x49, 0x49, 0x41}, {0x7F, 0x09, 0x09, 0x09, 0x01}, {0x3E, 0x41, 0x41, 0x49, 0x7A}, {0x7F, 0x08, 0x08, 0x08, 0x7F}, {0x00, 0x41, 0x7F, 0x41, 0x00}, {0x20, 0x40, 0x41, 0x3F, 0x01}, {0x7F, 0x08, 0x14, 0x22, 0x41}, {0x7F, 0x40, 0x40, 0x40, 0x40}, {0x7F, 0x02, 0x0C, 0x02, 0x7F}, {0x7F, 0x04, 0x08, 0x10, 0x7F}, {0x3E, 0x41, 0x41, 0x41, 0x3E}, {0x7F, 0x09, 0x09, 0x09, 0x06},
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, {0x7F, 0x09, 0x19, 0x29, 0x46}, {0x46, 0x49, 0x49, 0x49, 0x31}, {0x01, 0x01, 0x7F, 0x01, 0x01}, {0x3F, 0x40, 0x40, 0x40, 0x3F}, {0x1F, 0x20, 0x40, 0x20, 0x1F}, {0x3F, 0x40, 0x38, 0x40, 0x3F}, {0x63, 0x14, 0x08, 0x14, 0x63}, {0x07, 0x08, 0x70, 0x08, 0x07}, {0x61, 0x51, 0x49, 0x45, 0x43}
};

static void draw_char(int x, int y, char c, uint16_t color) {
    if (c < ' ' || c > 'Z') return;
    int idx = c - ' ';
    for (int i = 0; i < 5; i++) {
        for (int j = 0; j < 7; j++) {
            if ((font5x7[idx][i] >> j) & 1) draw_pixel_rot(x + i, y + j, color);
        }
    }
}

static void draw_string(int x, int y, const char *str, uint16_t color) {
    while (*str) { draw_char(x, y, *str, color); x += 6; str++; }
}

// --- Вспомогательная заливка прямоугольника ---
static void fill_rect(int x0, int y0, int w, int h, uint16_t color) {
    for (int y = y0; y < y0 + h; y++)
        for (int x = x0; x < x0 + w; x++)
            draw_pixel_rot(x, y, color);
}

// --- Строка по центру ячейки (шрифт 5x7, шаг 6 px) ---
static void draw_string_center(int cx, int y, const char *str, uint16_t color) {
    int w = 0;
    for (const char *p = str; *p; p++) w += 6;
    if (w > 0) w -= 1;               // последний символ без правого отступа
    draw_string(cx - w / 2, y, str, color);
}

// ================== СОСТОЯНИЕ МЕНЮ НАСТРОЕК ==================
#define MENU_CELLS 6

static int  s_menu_sel     = 0;     // активная ячейка (0..MENU_CELLS-1)
static bool s_menu_editing = false; // true = редактируем значение
static bool s_menu_active  = false; // true = меню открыто

void display_set_menu_state(int sel, bool editing, bool in_menu) {
    if (sel < 0) sel = 0;
    if (sel >= MENU_CELLS) sel = MENU_CELLS - 1;
    s_menu_sel     = sel;
    s_menu_editing = editing;
    s_menu_active  = in_menu;
}

// ================== НИЖНЯЯ ПАНЕЛЬ-МЕНЮ ==================
// Ячейки: MOD (Bass/Lead), GEN (Detroit/Industrial), KEY (тональность),
//         SCL (лад), BPM, LEN (количество шагов)
static void draw_bottom_bar(const pattern_t *pat, bool edit_mode) {
    static const char *note_names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};

    // Режим и жанр берем из subgenre (а не из высоты ноты - так надежнее)
    bool is_lead = (pat->subgenre == SUBGENRE_DETROIT_LEAD || pat->subgenre == SUBGENRE_INDUSTRIAL_LEAD);
    bool is_ind  = (pat->subgenre == SUBGENRE_INDUSTRIAL_BASS || pat->subgenre == SUBGENRE_INDUSTRIAL_LEAD);

    const char *labels[MENU_CELLS] = {"MOD", "GEN", "KEY", "SCL", "BPM", "LEN"};
    char vals[MENU_CELLS][5];       // 4 символа + '\0'

    snprintf(vals[0], sizeof(vals[0]), "%s", is_lead ? "LED" : "BAS");
    snprintf(vals[1], sizeof(vals[1]), "%s", is_ind ? "IND" : "DET");
    snprintf(vals[2], sizeof(vals[2]), "%s", note_names[pat->root_note % 12]);

    const char *sc = "---";
    switch (pat->scale) {
        case SCALE_MAJOR: sc = "MAJ"; break;
        case SCALE_MINOR: sc = "MIN"; break;
        case SCALE_DOR:   sc = "DOR"; break;
        case SCALE_FRIG:  sc = "FRG"; break;
        default:          sc = "---"; break;
    }
    snprintf(vals[3], sizeof(vals[3]), "%s", sc);
    snprintf(vals[4], sizeof(vals[4]), "%d", pat->bpm);
    snprintf(vals[5], sizeof(vals[5]), "%d", pat->length);

    const int bar_y  = LOGIC_H - 25; // панель 25 px
    const int cell_w = 26;           // шаг между ячейками
    const int box_w  = 24;           // ширина подсветки
    const int box_y  = bar_y + 1;
    const int box_h  = 23;

    for (int i = 0; i < MENU_CELLS; i++) {
        int x0 = i * cell_w + 1;

        bool active = s_menu_active && (i == s_menu_sel);
        uint16_t lcol = COLOR_TEXT;   // цвет подписи
        uint16_t vcol = COLOR_TEXT;   // цвет значения

        if (active) {
            if (s_menu_editing) {
                // Режим редактирования: белый фон, черный текст
                fill_rect(x0, box_y, box_w, box_h, COLOR_SELECT);
                lcol = COLOR_BG;
                vcol = COLOR_BG;
            } else {
                // Просто выбранная ячейка: синий фон, желтый текст
                fill_rect(x0, box_y, box_w, box_h, COLOR_MENU_SEL);
            }
        }

        int cx = x0 + box_w / 2;
        draw_string_center(cx, box_y + 2,  labels[i], lcol);
        draw_string_center(cx, box_y + 12, vals[i],   vcol);
    }

    // Ручное редактирование ноты (бывший "EDIT" в нижней панели)
    if (edit_mode) draw_string(2, 2, "EDIT", COLOR_EDIT);
}

void display_init(void) {
    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_NUM_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = GRAM_W * GRAM_H * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    lcd_st7735_config_t lcd_cfg = {
        .spi_host = SPI2_HOST, .pin_cs = PIN_NUM_CS, .pin_dc = PIN_NUM_DC, .pin_rst = PIN_NUM_RST,
        .width = GRAM_W, .height = GRAM_H,   // координаты = весь GRAM 132x162
        .x_offset = 0, .y_offset = 0,        // смещения не нужны: пишем весь GRAM
        .color_order = LCD_ST7735_COLOR_ORDER_RGB, .invert_color = false,
    };
    ESP_ERROR_CHECK(lcd_st7735_new(&lcd_cfg, &lcd_handle));
    ESP_LOGI(TAG, "Дисплей инициализирован!");
}

void display_draw_pattern(const pattern_t *pat, int playing_step, int selected_step, bool edit_mode) {
    // 1. Очистка фона - чистим весь GRAM, а не только логический экран
    for(int i = 0; i < GRAM_W * GRAM_H; i++) framebuffer[i] = COLOR_BG;

    int cols = 8;
    int rows = (pat->length + cols - 1) / cols;
    if (rows == 0) rows = 1;
    
    int grid_h = LOGIC_H - 25; 
    int box_w = LOGIC_W / cols; 
    int box_h = grid_h / rows;  
    
    // 2. Отрисовка сетки шагов
    for (int i = 0; i < pat->length; i++) {
        int r = i / cols;
        int c = i % cols;
        int x0 = c * box_w;
        int y0 = r * box_h;

        uint16_t fill = (pat->notes[i] == -1) ? COLOR_STEP_OFF : COLOR_STEP_NOTE;
        if (i == playing_step && playing_step != -1) fill = COLOR_STEP_PLAY;

        for (int y = y0 + 1; y < y0 + box_h - 1; y++)
            for (int x = x0 + 1; x < x0 + box_w - 1; x++)
                draw_pixel_rot(x, y, fill);

        if (i == selected_step) {
            for (int x = x0; x < x0 + box_w; x++) { 
                draw_pixel_rot(x, y0, COLOR_SELECT); 
                draw_pixel_rot(x, y0 + box_h - 1, COLOR_SELECT); 
            }
            for (int y = y0; y < y0 + box_h; y++) { 
                draw_pixel_rot(x0, y, COLOR_SELECT); 
                draw_pixel_rot(x0 + box_w - 1, y, COLOR_SELECT); 
            }
        }
    }

    // --- 3. НИЖНЯЯ ПАНЕЛЬ-МЕНЮ ---
    draw_bottom_bar(pat, edit_mode);

    // 4. Отправка на экран - отправляем весь GRAM (132x162)
    lcd_st7735_draw_bitmap(lcd_handle, 0, 0, GRAM_W, GRAM_H, framebuffer);
    vTaskDelay(pdMS_TO_TICKS(5)); 
}