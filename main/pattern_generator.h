#ifndef PATTERN_GENERATOR_H
#define PATTERN_GENERATOR_H

#include <stdint.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

#define MAX_PATTERN_STEPS 64

typedef enum {
    SUBGENRE_DETROIT_BASS = 0,
    SUBGENRE_DETROIT_LEAD,
    SUBGENRE_INDUSTRIAL_BASS,
    SUBGENRE_INDUSTRIAL_LEAD,
    SUBGENRE_COUNT
} subgenre_t;

typedef enum {
    SCALE_MAJOR = 0,
    SCALE_MINOR,
    SCALE_DOR,
    SCALE_FRIG,
    SCALE_ATONAL,
    SCALE_COUNT
} scale_type_t;

typedef struct {
    int8_t   notes[MAX_PATTERN_STEPS];
    uint8_t  length;                   
    uint8_t  bpm;                      
    uint8_t  root_note;                
    subgenre_t  subgenre;
    scale_type_t scale;                
    uint16_t note_count;               
} pattern_t;

void pattern_init(pattern_t *pat, subgenre_t sub, uint8_t root_note, uint8_t bpm, uint8_t length);
void pattern_generate(pattern_t *pat);
void pattern_generate_seeded(pattern_t *pat, uint32_t seed);

// Принудительно задать лад для генерации (выбор из меню):
//   -1        - лад выбирается случайно по SCALE_PROBS (поведение по умолчанию)
//   0..3      - SCALE_MAJOR / SCALE_MINOR / SCALE_DOR / SCALE_FRIG
void pattern_set_forced_scale(int scale);
const char *midi_note_name(uint8_t note);
const char *subgenre_name(subgenre_t s);
const char *scale_name(scale_type_t s);

// Новая функция для получения следующей/предыдущей ноты в ладу
int8_t get_next_scale_note(int8_t current_note, int8_t root_note, scale_type_t scale_type, int direction);

#ifdef __cplusplus
}
#endif
#endif