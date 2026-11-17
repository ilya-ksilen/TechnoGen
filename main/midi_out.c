#include "midi_out.h"
#include "driver/uart.h"

#define MIDI_UART_NUM UART_NUM_2
#define MIDI_TX_PIN   17

void midi_out_init(void) {
    uart_config_t uart_cfg = {
        .baud_rate = 31250, .data_bits = UART_DATA_8_BITS, .parity = UART_PARITY_DISABLE,
        .stop_bits = UART_STOP_BITS_1, .flow_ctrl = UART_HW_FLOWCTRL_DISABLE, .source_clk = UART_SCLK_DEFAULT,
    };
    uart_param_config(MIDI_UART_NUM, &uart_cfg);
    uart_set_pin(MIDI_UART_NUM, MIDI_TX_PIN, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE, UART_PIN_NO_CHANGE);
    uart_driver_install(MIDI_UART_NUM, 256, 256, 0, NULL, 0);
}

void midi_send_note_on(uint8_t note, uint8_t velocity) {
    uint8_t msg[3] = {0x90, note, velocity};
    uart_write_bytes(MIDI_UART_NUM, (const char*)msg, 3);
}

void midi_send_note_off(uint8_t note) {
    uint8_t msg[3] = {0x80, note, 0};
    uart_write_bytes(MIDI_UART_NUM, (const char*)msg, 3);
}