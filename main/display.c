#include "display.h"
#include "driver/spi_master.h"
#include "driver/gpio.h"
#include "esp_lcd_panel_io.h"
#include "esp_lcd_panel_ops.h"
#include "st7735.h" // Новый заголовочный файл
#include "esp_log.h"

static const char *TAG = "DISPLAY";

// Пины SPI (согласно вашей схеме)
#define PIN_NUM_MOSI 11
#define PIN_NUM_CLK  12
#define PIN_NUM_CS   10
#define PIN_NUM_DC   9
#define PIN_NUM_RST  8

// Разрешение вашего дисплея 1.8" - сделал горизонтальным
#define LCD_H_RES 160
#define LCD_V_RES 128

static lcd_st7735_t *lcd_handle = NULL;

void display_init(void) {
    ESP_LOGI(TAG, "Инициализация SPI шины...");
    
    // 1. Настройка SPI
    spi_bus_config_t buscfg = {
        .mosi_io_num = PIN_NUM_MOSI,
        .miso_io_num = -1,
        .sclk_io_num = PIN_NUM_CLK,
        .quadwp_io_num = -1,
        .quadhd_io_num = -1,
        .max_transfer_sz = LCD_H_RES * LCD_V_RES * sizeof(uint16_t),
    };
    ESP_ERROR_CHECK(spi_bus_initialize(SPI2_HOST, &buscfg, SPI_DMA_CH_AUTO));

    // 2. Настройка и инициализация дисплея
    lcd_st7735_config_t lcd_cfg = {
        .spi_host = SPI2_HOST,
        .pin_cs = PIN_NUM_CS,
        .pin_dc = PIN_NUM_DC,
        .pin_rst = PIN_NUM_RST,
        .width = LCD_H_RES,
        .height = LCD_V_RES,
        .x_offset = 2, // При необходимости скорректируйте смещение
        .y_offset = 2, // При необходимости скорректируйте смещение
        .color_order = LCD_ST7735_COLOR_ORDER_BGR, 
        .invert_color = true,
    };
    
    ESP_ERROR_CHECK(lcd_st7735_new(&lcd_cfg, &lcd_handle));
    
    ESP_LOGI(TAG, "Дисплей инициализирован!");
}

void display_draw_pattern(const pattern_t *pat, int playing_step, int selected_step) {
    static uint16_t framebuffer[LCD_H_RES * LCD_V_RES];
    
    uint16_t black  = 0x0000;
    uint16_t grey   = 0x4208;
    uint16_t orange = 0xFD20;
    uint16_t yellow = 0xFFE0; // Цвет текущего играющего шага (желтый)
    uint16_t white  = 0xFFFF; // Цвет рамки выбранного шага

    for(int i = 0; i < LCD_H_RES * LCD_V_RES; i++) framebuffer[i] = black;

    int box_size = 24;
    int start_x = 10;
    int start_y = 20;
    int spacing = 4;
    
    for (int i = 0; i < 16; i++) {
        int row = i / 4;
        int col = i % 4;
        
        int x0 = start_x + col * (box_size + spacing);
        int y0 = start_y + row * (box_size + spacing);
        
        uint16_t color = grey;
        if (i == playing_step) color = yellow;        // Играющая нота (желтый)
        else if (pat->notes[i] != -1) color = orange; // Нота есть (оранжевый)

        // Заливка квадрата
        for (int y = y0; y < y0 + box_size; y++) {
            for (int x = x0; x < x0 + box_size; x++) {
                if (x >= 0 && x < LCD_H_RES && y >= 0 && y < LCD_V_RES) {
                    framebuffer[y * LCD_H_RES + x] = color;
                }
            }
        }

        // Рисуем белую рамку, если шаг выбран
        if (i == selected_step) {
            for (int x = x0 - 1; x <= x0 + box_size; x++) {
                if (x >= 0 && x < LCD_H_RES) {
                    if (y0 - 1 >= 0) framebuffer[(y0 - 1) * LCD_H_RES + x] = white;
                    if (y0 + box_size < LCD_V_RES) framebuffer[(y0 + box_size) * LCD_H_RES + x] = white;
                }
            }
            for (int y = y0 - 1; y <= y0 + box_size; y++) {
                if (y >= 0 && y < LCD_V_RES) {
                    if (x0 - 1 >= 0) framebuffer[y * LCD_H_RES + (x0 - 1)] = white;
                    if (x0 + box_size < LCD_H_RES) framebuffer[y * LCD_H_RES + (x0 + box_size)] = white;
                }
            }
        }
    }
    
    lcd_st7735_draw_bitmap(lcd_handle, 0, 0, LCD_H_RES, LCD_V_RES, framebuffer);
}