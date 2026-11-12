#ifndef MIDI_OUT_H
#define MIDI_OUT_H

#include <stdint.h>

// Инициализация UART для MIDI (31250 бод, 8-N-1)
void midi_out_init(void);

// Отправка MIDI-сообщений
void midi_send_note_on(uint8_t note, uint8_t velocity);
void midi_send_note_off(uint8_t note);

#endif // MIDI_OUT_H