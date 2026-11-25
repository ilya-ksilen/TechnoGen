#include "pattern_generator.h"

#include <string.h>
#include <stdio.h>
#include <stddef.h>
#include "esp_random.h"
#include "esp_log.h"

static const char *TAG = "PATGEN";

/* =========================================================================
 * Музыкальные данные
 * ========================================================================= */

static const int8_t SCALE_MAJOR_ARR[] = {0, 2, 4, 5, 7, 9, 11};
static const int8_t SCALE_MINOR_ARR[] = {0, 2, 3, 5, 7, 8, 10};
static const int8_t SCALE_DOR_ARR[]   = {0, 2, 3, 5, 7, 9, 10};
static const int8_t SCALE_FRIG_ARR[]  = {0, 1, 3, 5, 7, 8, 10};

/** Вернуть указатель на массив лада и его длину (через *len_out). */
static const int8_t *get_scale(scale_type_t t, uint8_t *len_out)
{
    switch (t) {
    case SCALE_MAJOR: *len_out = sizeof(SCALE_MAJOR_ARR); return SCALE_MAJOR_ARR;
    case SCALE_MINOR: *len_out = sizeof(SCALE_MINOR_ARR); return SCALE_MINOR_ARR;
    case SCALE_DOR:   *len_out = sizeof(SCALE_DOR_ARR);   return SCALE_DOR_ARR;
    case SCALE_FRIG:  *len_out = sizeof(SCALE_FRIG_ARR);  return SCALE_FRIG_ARR;
    default:          *len_out = 0;                       return NULL;
    }
}

/** Вероятности выбора лада: [subgenre][scale_type]. Порядок совпадает с enum. */
static const float SCALE_PROBS[SUBGENRE_COUNT][SCALE_COUNT] = {
    /*                         major  minor   dor   frig  atonal */
    [SUBGENRE_DETROIT_BASS]    = {0.075f, 0.375f, 0.225f, 0.325f, 0.0f  },
    [SUBGENRE_DETROIT_LEAD]    = {0.075f, 0.325f, 0.375f, 0.225f, 0.0f  },
    [SUBGENRE_INDUSTRIAL_BASS] = {0.025f, 0.375f, 0.125f, 0.475f, 0.0f  },
    [SUBGENRE_INDUSTRIAL_LEAD] = {0.025f, 0.225f, 0.125f, 0.350f, 0.275f},
};

/** Плотность на каждом из 16 шагов. */
static const float DENSITY[SUBGENRE_COUNT][16] = {
    [SUBGENRE_DETROIT_BASS]    = {0.90f,0.35f,0.65f,0.40f,0.55f,0.30f,0.65f,0.45f,
                                  0.80f,0.35f,0.65f,0.40f,0.55f,0.30f,0.70f,0.35f},
    [SUBGENRE_DETROIT_LEAD]    = {0.75f,0.20f,0.40f,0.25f,0.50f,0.30f,0.45f,0.35f,
                                  0.65f,0.25f,0.45f,0.30f,0.55f,0.20f,0.50f,0.25f},
    [SUBGENRE_INDUSTRIAL_BASS] = {0.70f,0.55f,0.65f,0.50f,0.60f,0.45f,0.65f,0.55f,
                                  0.75f,0.55f,0.65f,0.50f,0.65f,0.45f,0.70f,0.50f},
    [SUBGENRE_INDUSTRIAL_LEAD] = {0.50f,0.15f,0.25f,0.15f,0.35f,0.20f,0.30f,0.20f,
                                  0.45f,0.10f,0.20f,0.15f,0.35f,0.10f,0.25f,0.15f},
};

typedef struct {
    uint8_t interval;
    float   p_strong;
    float   p_weak;
    float   p_even;
} interval_prob_t;

static const interval_prob_t INTERVALS_DETROIT_BASS[] = {
    { 0, 0.30f,  0.15f,  0.20f },
    { 1, 0.075f, 0.20f,  0.175f},
    { 2, 0.075f, 0.20f,  0.175f},
    { 3, 0.10f,  0.125f, 0.125f},
    { 4, 0.10f,  0.125f, 0.125f},
    { 5, 0.10f,  0.05f,  0.05f },
    { 7, 0.10f,  0.05f,  0.05f },
    {12, 0.15f,  0.10f,  0.10f },
};
static const interval_prob_t INTERVALS_DETROIT_LEAD[] = {
    { 0, 0.15f,  0.15f,  0.20f },
    { 1, 0.075f, 0.10f,  0.075f},
    { 2, 0.075f, 0.10f,  0.075f},
    { 3, 0.125f, 0.125f, 0.10f },
    { 4, 0.125f, 0.125f, 0.10f },
    { 5, 0.125f, 0.10f,  0.10f },
    { 7, 0.125f, 0.10f,  0.10f },
    {12, 0.20f,  0.20f,  0.25f },
};
static const interval_prob_t INTERVALS_INDUSTRIAL_BASS[] = {
    { 0, 0.10f,  0.10f,  0.15f },
    { 1, 0.10f,  0.125f, 0.125f},
    { 2, 0.10f,  0.125f, 0.125f},
    { 3, 0.075f, 0.075f, 0.075f},
    { 4, 0.075f, 0.075f, 0.075f},
    { 5, 0.10f,  0.075f, 0.075f},
    { 6, 0.10f,  0.10f,  0.05f },
    { 7, 0.10f,  0.075f, 0.075f},
    {12, 0.25f,  0.25f,  0.25f },
};
static const interval_prob_t INTERVALS_INDUSTRIAL_LEAD[] = {
    { 0, 0.45f,  0.45f,  0.50f },
    { 1, 0.05f,  0.075f, 0.05f },
    { 2, 0.05f,  0.075f, 0.05f },
    { 3, 0.05f,  0.05f,  0.05f },
    { 4, 0.05f,  0.05f,  0.05f },
    { 5, 0.075f, 0.05f,  0.05f },
    { 6, 0.05f,  0.05f,  0.05f },
    { 7, 0.075f, 0.05f,  0.05f },
    {12, 0.15f,  0.15f,  0.15f },
};

/** Параметры суб-жанра одним куском (указатель на массив + верхние вероятности + лимит). */
typedef struct {
    const interval_prob_t *intervals;
    uint8_t intervals_count;
    float   upper_strong;
    float   upper_weak;
    float   upper_even;
    int8_t  max_dist;
} subgenre_params_t;

static const subgenre_params_t PARAMS[SUBGENRE_COUNT] = {
    [SUBGENRE_DETROIT_BASS] = {
        .intervals = INTERVALS_DETROIT_BASS,
        .intervals_count = sizeof(INTERVALS_DETROIT_BASS) / sizeof(INTERVALS_DETROIT_BASS[0]),
        .upper_strong = 0.40f, .upper_weak = 0.55f, .upper_even = 0.50f,
        .max_dist = 7,
    },
    [SUBGENRE_DETROIT_LEAD] = {
        .intervals = INTERVALS_DETROIT_LEAD,
        .intervals_count = sizeof(INTERVALS_DETROIT_LEAD) / sizeof(INTERVALS_DETROIT_LEAD[0]),
        .upper_strong = 0.50f, .upper_weak = 0.55f, .upper_even = 0.50f,
        .max_dist = 10,
    },
    [SUBGENRE_INDUSTRIAL_BASS] = {
        .intervals = INTERVALS_INDUSTRIAL_BASS,
        .intervals_count = sizeof(INTERVALS_INDUSTRIAL_BASS) / sizeof(INTERVALS_INDUSTRIAL_BASS[0]),
        .upper_strong = 0.45f, .upper_weak = 0.55f, .upper_even = 0.50f,
        .max_dist = 9,
    },
    [SUBGENRE_INDUSTRIAL_LEAD] = {
        .intervals = INTERVALS_INDUSTRIAL_LEAD,
        .intervals_count = sizeof(INTERVALS_INDUSTRIAL_LEAD) / sizeof(INTERVALS_INDUSTRIAL_LEAD[0]),
        .upper_strong = 0.50f, .upper_weak = 0.50f, .upper_even = 0.50f,
        .max_dist = 9,
    },
};

/* =========================================================================
 * RNG
 * ========================================================================= */

static uint32_t s_rng_state = 0;
static bool     s_use_esp = true;

/** Аппаратный или детерминированный uint32. */
static uint32_t rng_next(void)
{
    if (s_use_esp) return esp_random();
    // xorshift32 (не может работать с 0)
    uint32_t x = s_rng_state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    s_rng_state = x;
    return x;
}

/** Случайное число [0.0 .. 1.0]. */
static float random_float(void)
{
    return (float)rng_next() / (float)0xFFFFFFFFu;
}

/* =========================================================================
 * Вспомогательные функции
 * ========================================================================= */

/**
 * Привязка к ближайшей ноте лада. Работает с относительными полутонами
 * (не MIDI-нотами). Корректно обрабатывает отрицательные значения.
 */
static int8_t snap_to_scale(int16_t note, const int8_t *scale, uint8_t scale_len)
{
    if (scale == NULL || scale_len == 0) return (int8_t)note;

    // floor-деление и истинный модуль (важно для отрицательных)
    int16_t octave = (note >= 0) ? (note / 12) : ((note - 11) / 12);
    int16_t pitch  = note - octave * 12; // 0..11

    int16_t best = 0;
    int16_t best_dist = 1000;
    for (uint8_t i = 0; i < scale_len; i++) {
        for (int8_t k = -1; k <= 1; k++) {
            int16_t cand = scale[i] + k * 12;
            int16_t dist = (cand > pitch) ? (cand - pitch) : (pitch - cand);
            // Сначала по дистанции, при равенстве — меньшее значение (как в Python)
            if (dist < best_dist || (dist == best_dist && cand < best)) {
                best_dist = dist;
                best = cand;
            }
        }
    }
    return (int8_t)(octave * 12 + best);
}

/** Взвешенный выбор индекса 0..n-1 по массиву весов. */
static uint8_t weighted_index(const float *probs, uint8_t n)
{
    float total = 0.0f;
    for (uint8_t i = 0; i < n; i++) total += probs[i];
    float r = random_float() * total;
    float acc = 0.0f;
    for (uint8_t i = 0; i < n; i++) {
        acc += probs[i];
        if (acc >= r) return i;
    }
    return n - 1;
}

/** Первая нота: степень 1, 3 или 5 (индексы 0/2/4 в массиве лада). */
static int8_t start_note(scale_type_t scale_type)
{
    uint8_t len = 0;
    const int8_t *scale = get_scale(scale_type, &len);
    if (scale == NULL || len < 5) return 0;

    static const float DEGREE_PROBS[3] = {0.80f, 0.15f, 0.05f};
    uint8_t idx = weighted_index(DEGREE_PROBS, 3); // 0, 1, 2
    return scale[idx * 2]; // -> scale[0], scale[2], scale[4]
}

/** Бакет шага: 0=strong, 1=weak, 2=even. */
static uint8_t step_bucket(uint8_t step0)
{
    uint8_t m = step0 & 0x03;
    if (m == 0) return 0; // 0,4,8,12
    if (m == 2) return 1; // 2,6,10,14
    return 2;             // 1,3,5,7,9,11,13,15
}

/** Выбор интервала для бакета (возвращает полутоны). */
static uint8_t select_interval(const subgenre_params_t *p, uint8_t bucket)
{
    float total = 0.0f;
    for (uint8_t i = 0; i < p->intervals_count; i++) {
        total += (bucket == 0) ? p->intervals[i].p_strong
               : (bucket == 1) ? p->intervals[i].p_weak
               :                 p->intervals[i].p_even;
    }
    float r = random_float() * total;
    float acc = 0.0f;
    for (uint8_t i = 0; i < p->intervals_count; i++) {
        acc += (bucket == 0) ? p->intervals[i].p_strong
             : (bucket == 1) ? p->intervals[i].p_weak
             :                 p->intervals[i].p_even;
        if (acc >= r) return p->intervals[i].interval;
    }
    return p->intervals[p->intervals_count - 1].interval;
}

/* =========================================================================
 * Генерация
 * ========================================================================= */

/** Заполнить один такт (16 шагов), начиная с индекса bar_start. */
static void generate_bar(pattern_t *pat, uint8_t bar_start, int8_t *buffer_note)
{
    const subgenre_params_t *p = &PARAMS[pat->subgenre];
    uint8_t scale_len = 0;
    const int8_t *scale = get_scale(pat->scale, &scale_len);

    for (uint8_t step = 0; step < 16; step++) {
        // Длина паттерна может быть не кратна 16 - не выходим за её пределы
        if ((int)(bar_start + step) >= (int)pat->length) break;

        // 1) Бросок плотности
        if (random_float() > DENSITY[pat->subgenre][step]) {
            pat->notes[bar_start + step] = -1;
            continue;
        }

        // 2) Определить бакет и выбрать интервал
        uint8_t bucket = step_bucket(step);
        uint8_t interval = select_interval(p, bucket);

        // 3) Направление
        float upper = (bucket == 0) ? p->upper_strong
                    : (bucket == 1) ? p->upper_weak
                    :                 p->upper_even;
        int8_t dir = (random_float() < upper) ? 1 : -1;

        // 4) Кандидат и привязка к ладу
        int16_t candidate = (int16_t)(*buffer_note) + (int16_t)interval * dir;
        candidate = snap_to_scale(candidate, scale, scale_len);

        // 5) Ограничение по расстоянию
        if (scale != NULL && p->max_dist > 0 &&
            (candidate > p->max_dist || candidate < -p->max_dist)) {
            candidate = (int16_t)(*buffer_note) - (int16_t)interval * dir;
            candidate = snap_to_scale(candidate, scale, scale_len);
            if (candidate > p->max_dist || candidate < -p->max_dist) {
                candidate = *buffer_note;
            }
        }

        pat->notes[bar_start + step] = (int8_t)candidate;
        *buffer_note = (int8_t)candidate;
        pat->note_count++;
    }
}

void pattern_init(pattern_t *pat, subgenre_t sub, uint8_t root_note,
                  uint8_t bpm, uint8_t length)
{
    memset(pat, 0, sizeof(*pat));
    pat->subgenre = sub;
    pat->root_note = root_note;
    pat->bpm = bpm;
    pat->length = length;
    // Лад выберем в pattern_generate — как в Python SCALE_PROBS
    pat->scale = SCALE_MINOR;
    for (uint8_t i = 0; i < MAX_PATTERN_STEPS; i++) pat->notes[i] = -1;
}

// Фиксированный лад: -1 = случайный выбор (по умолчанию), 0..3 = задан пользователем
static int s_forced_scale = -1;

void pattern_set_forced_scale(int scale)
{
    if (scale < -1 || scale >= (int)SCALE_COUNT) return;
    s_forced_scale = scale;
}

static void generate_common(pattern_t *pat)
{
    if (pat->length == 0 || pat->length > MAX_PATTERN_STEPS) {
        ESP_LOGE(TAG, "Неверная длина паттерна: %u", pat->length);
        return;
    }

    // 1) Лад: либо заданный вручную (меню), либо бросок по SCALE_PROBS
    if (s_forced_scale >= 0) {
        pat->scale = (scale_type_t)s_forced_scale;
        ESP_LOGI(TAG, "Лад задан вручную: %s", scale_name(pat->scale));
    } else {
        const float *probs = SCALE_PROBS[pat->subgenre];
        pat->scale = (scale_type_t)weighted_index(probs, SCALE_COUNT);
        ESP_LOGI(TAG, "Выбран лад: %s", scale_name(pat->scale));
    }

    // 2) Начальная относительная нота
    int8_t buffer_note = start_note(pat->scale);

    // 3) Генерируем тактами по 16 шагов, пока не покроем length
    //    (length может быть любым, например 14 -> генерируем один такт, обрежется по length)
    pat->note_count = 0;
    uint8_t bars = (uint8_t)((pat->length + 15) / 16);
    for (uint8_t b = 0; b < bars; b++) {
        generate_bar(pat, b * 16, &buffer_note);
    }

    // 4) Перевод в абсолютные MIDI-ноты (root + relative)
    for (uint8_t i = 0; i < pat->length; i++) {
        if (pat->notes[i] != -1) { // Исправлено: проверяем только на паузу
            pat->notes[i] = (int8_t)(pat->root_note + pat->notes[i]);
        }
    }
}

void pattern_generate(pattern_t *pat)
{
    s_use_esp = true;
    generate_common(pat);
}

void pattern_generate_seeded(pattern_t *pat, uint32_t seed)
{
    s_rng_state = seed ? seed : 1; // xorshift не работает с 0
    s_use_esp = false;
    generate_common(pat);
}

/* =========================================================================
 * Утилиты для логов
 * ========================================================================= */

const char *midi_note_name(uint8_t note)
{
    static const char *names[] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    static char buf[8];
    snprintf(buf, sizeof(buf), "%s%d", names[note % 12], (int)(note / 12) - 1);
    return buf;
}

const char *subgenre_name(subgenre_t s)
{
    switch (s) {
    case SUBGENRE_DETROIT_BASS:    return "detroit_bass";
    case SUBGENRE_DETROIT_LEAD:    return "detroit_lead";
    case SUBGENRE_INDUSTRIAL_BASS: return "industrial_bass";
    case SUBGENRE_INDUSTRIAL_LEAD: return "industrial_lead";
    default:                       return "?";
    }
}

const char *scale_name(scale_type_t s)
{
    switch (s) {
    case SCALE_MAJOR:  return "major";
    case SCALE_MINOR:  return "minor";
    case SCALE_DOR:    return "dor";
    case SCALE_FRIG:   return "frig";
    case SCALE_ATONAL: return "atonal";
    default:           return "?";
    }
}

int8_t get_next_scale_note(int8_t current_note, int8_t root_note, scale_type_t scale_type, int direction) {
    uint8_t len = 0;
    const int8_t *scale = get_scale(scale_type, &len);
    if (scale == NULL || len == 0) return current_note + direction;

    int8_t note = current_note + direction;
    while (1) {
        int8_t diff = note - root_note;
        int8_t oct = diff / 12;
        int8_t pit = diff % 12;
        if (pit < 0) { pit += 12; oct -= 1; }
        
        for (int i = 0; i < len; i++) {
            if (scale[i] == pit) {
                return note;
            }
        }
        note += direction;
    }
}