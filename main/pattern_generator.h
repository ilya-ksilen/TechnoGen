#ifndef PATTERN_GENERATOR_H
#define PATTERN_GENERATOR_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_PATTERN_STEPS 64

/** Жанр × режим (партия). Один и тот же порядок, что в таблицах ниже. */
typedef enum {
    SUBGENRE_DETROIT_BASS = 0,
    SUBGENRE_DETROIT_LEAD,
    SUBGENRE_INDUSTRIAL_BASS,
    SUBGENRE_INDUSTRIAL_LEAD,
    SUBGENRE_COUNT
} subgenre_t;

/** Музыкальные лады. */
typedef enum {
    SCALE_MAJOR = 0,
    SCALE_MINOR,
    SCALE_DOR,
    SCALE_FRIG,
    SCALE_ATONAL,   // без лада (scale == NULL в Python)
    SCALE_COUNT
} scale_type_t;

/** Состояние паттерна. Аналог словаря state в Python. */
typedef struct {
    int8_t   notes[MAX_PATTERN_STEPS]; // -1 = пауза, 0..127 = MIDI-нота
    uint8_t  length;                   // длина в шагах: 16/32/64
    uint8_t  bpm;                      // темп
    uint8_t  root_note;                // MIDI-корень (36 — бас, 60 — лид)
    subgenre_t  subgenre;
    scale_type_t scale;                // выбранный лад (после броска)
    uint16_t note_count;               // сколько нот сгенерировано
} pattern_t;

/** Инициализация нулями и дефолтами. */
void pattern_init(pattern_t *pat,
                  subgenre_t sub,
                  uint8_t root_note,
                  uint8_t bpm,
                  uint8_t length);

/** Сгенерировать паттерн (использует аппаратный RNG). */
void pattern_generate(pattern_t *pat);

/** Сгенерировать с воспроизводимым seed (для отладки). */
void pattern_generate_seeded(pattern_t *pat, uint32_t seed);

/** Утилита для логов: MIDI-нота -> "C-1", "A#4" и т.п. Возвращает статический буфер. */
const char *midi_note_name(uint8_t note);

const char *subgenre_name(subgenre_t s);
const char *scale_name(scale_type_t s);

#ifdef __cplusplus
}
#endif

#endif // PATTERN_GENERATOR_H