#include "driver/uart.h"
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

#define MIDI_UART_NUM UART_NUM_2
#define MIDI_TX_PIN   17

static SemaphoreHandle_t midi_mutex = NULL;

void midi_out_init_static(SemaphoreHandle_t mutex) {
    midi_mutex = mutex;
    uart_config_t uart_cfg = { .baud_rate = 31250, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE, .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE };
    uart_param_config(MIDI_UART_NUM, &uart_cfg);
    uart_set_pin(MIDI_UART_NUM, MIDI_TX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_driver_install(MIDI_UART_NUM, 256, 256, 0, NULL, 0);
}

// Атомарная отправка 3 байт
void midi_send_note_atomic(uint8_t status, uint8_t note, uint8_t vel) {
    if (xSemaphoreTake(midi_mutex, pdMS_TO_TICKS(10)) == pdTRUE) {
        uint8_t msg[3] = {status, note, vel};
        uart_write_bytes(MIDI_UART_NUM, (const char*)msg, 3);
        xSemaphoreGive(midi_mutex);
    }
}