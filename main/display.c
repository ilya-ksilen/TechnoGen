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

#define PHYS_H 128
#define PHYS_V 160
#define LOGIC_H 160
#define LOGIC_V 128

static lcd_st7735_t *lcd_handle = NULL;
static uint16_t framebuffer[PHYS_H * PHYS_V];

// Цвета Digitakt
#define COLOR_BG          0x0000 // Черный
#define COLOR_TEXT        0xFFE0 // Желтый
#define COLOR_STEP_OFF    0x4208 // Серый пустой
#define COLOR_STEP_NOTE   0xFD20 // Оранжевая нота
#define COLOR_STEP_PLAY   0xF800 // Красный играющий
#define COLOR_SELECT      0xFFFF // Белая рамка
#define COLOR_EDIT        0xF800 // Красный текст

static inline void draw_pixel_rot(int lx, int ly, uint16_t color) {
    if (lx >= 0 && lx < LOGIC_H && ly >= 0 && ly < LOGIC_V) {
        int px = PHYS_H - 1 - ly; 
        int py = lx;
        framebuffer[py * PHYS_H + px] = color;
    }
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

void display_init(void) {
    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_NUM_MOSI, .miso_io_num = -1, .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1, .quadhd_io_num = -1, .max_transfer_sz = PHYS_H * PHYS_V * 2,
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    lcd_st7735_config_t lcd_cfg = {
        .spi_host = SPI2_HOST, .pin_cs = PIN_NUM_CS, .pin_dc = PIN_NUM_DC, .pin_rst = PIN_NUM_RST,
        .width = PHYS_H, .height = PHYS_V,
        .x_offset = 1, .y_offset = 2,      
        .color_order = LCD_ST7735_COLOR_ORDER_RGB, .invert_color = false,
    };
    ESP_ERROR_CHECK(lcd_st7735_new(&lcd_cfg, &lcd_handle));
    ESP_LOGI(TAG, "Дисплей инициализирован!");
}

void display_draw_pattern(const pattern_t *pat, int playing_step, int selected_step, bool edit_mode) {
    // 1. Очистка фона
    for(int i = 0; i < PHYS_H * PHYS_V; i++) framebuffer[i] = COLOR_BG;

    int cols = 8;
    int rows = (pat->length + cols - 1) / cols;
    if (rows == 0) rows = 1;
    
    int grid_h = LOGIC_V - 25; 
    int box_w = LOGIC_H / cols; 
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

    // --- 3. НИЖНЯЯ ПАНЕЛЬ С ТЕКСТОМ ---
    int text_y = LOGIC_V - 15;
    char buf[32];
    
    // Массив с названиями нот (без октавы)
    const char* note_names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    const char* root_str = note_names[pat->root_note % 12];

    // Сокращенные названия ладов
    const char* scale_short = "MIN";
    switch(pat->scale) {
        case SCALE_MAJOR: scale_short = "MAJ"; break;
        case SCALE_MINOR: scale_short = "MIN"; break;
        case SCALE_DOR:   scale_short = "DOR"; break;
        case SCALE_FRIG:  scale_short = "FRG"; break;
        default:          scale_short = "UNK"; break;
    }

    // 1. Режим (BASS/LEAD) - фиксировано на X=2
    draw_string(2, text_y, (pat->root_note < 50) ? "BASS" : "LEAD", COLOR_TEXT);

    // 2. Нота (Root) - фиксировано на X=28
    draw_string(28, text_y, root_str, COLOR_TEXT);

    // 3. Лад (Scale) - фиксировано на X=42
    draw_string(42, text_y, scale_short, COLOR_TEXT);

    // 4. BPM - фиксировано на X=65
    snprintf(buf, sizeof(buf), "%dbpm", pat->bpm);
    draw_string(65, text_y, buf, COLOR_TEXT);

    // 5. Шаги или EDIT - фиксировано на X=105
    if (edit_mode) {
        draw_string(105, text_y, "EDIT", COLOR_EDIT); 
    } else {
        snprintf(buf, sizeof(buf), %d, pat->length);
        draw_string(105, text_y, buf, COLOR_TEXT);
    }

    // 4. Отправка на экран
    lcd_st7735_draw_bitmap(lcd_handle, 0, 0, PHYS_H, PHYS_V, framebuffer);
    vTaskDelay(pdMS_TO_TICKS(5)); 
}