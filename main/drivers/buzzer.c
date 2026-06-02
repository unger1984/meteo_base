/*
 * Драйвер зуммера будильника (пьезо на GPIO4, тон через LEDC/ШИМ).
 *
 * Фоновая задача играет выбранную мелодию по кругу, пока активен флаг; ноты
 * держим около резонанса пьезо (~4 кГц) — там громче всего. Управление:
 * buzzer_play(мелодия) / buzzer_stop().
 */
#include "buzzer.h"

#include <stddef.h>
#include <stdbool.h>
#include <stdint.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "driver/ledc.h"
#include "driver/gpio.h"

#define BUZZER_GPIO      GPIO_NUM_4
#define BUZZER_FREQ_HZ   4000
#define NOTE_GAP_MS      18

static volatile bool            s_active = false;
static volatile buzzer_melody_t s_melody = BUZZER_TETRIS;

// --- Низкий уровень: LEDC ----------------------------------------------------

static void ledc_setup(void)
{
    ledc_timer_config_t timer = {
        .speed_mode      = LEDC_LOW_SPEED_MODE,
        .timer_num       = LEDC_TIMER_0,
        .duty_resolution = LEDC_TIMER_10_BIT,
        .freq_hz         = BUZZER_FREQ_HZ,
        .clk_cfg         = LEDC_AUTO_CLK,
    };
    ledc_timer_config(&timer);

    ledc_channel_config_t ch = {
        .gpio_num   = BUZZER_GPIO,
        .speed_mode = LEDC_LOW_SPEED_MODE,
        .channel    = LEDC_CHANNEL_0,
        .timer_sel  = LEDC_TIMER_0,
        .duty       = 0,
        .hpoint     = 0,
    };
    ledc_channel_config(&ch);
}

static void tone(bool on)
{
    ledc_set_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0, on ? 512 : 0);
    ledc_update_duty(LEDC_LOW_SPEED_MODE, LEDC_CHANNEL_0);
}

// --- Ноты и мелодии ----------------------------------------------------------

typedef struct { uint16_t freq; uint16_t dur_ms; } note_t;

static void play_note(const note_t *n)
{
    if (n->freq == 0) {
        tone(false);
        vTaskDelay(pdMS_TO_TICKS(n->dur_ms));
        return;
    }
    ledc_set_freq(LEDC_LOW_SPEED_MODE, LEDC_TIMER_0, n->freq);
    tone(true);
    int d = (n->dur_ms > NOTE_GAP_MS) ? (n->dur_ms - NOTE_GAP_MS) : n->dur_ms;
    vTaskDelay(pdMS_TO_TICKS(d));
    tone(false);
    vTaskDelay(pdMS_TO_TICKS(NOTE_GAP_MS));
}

// Частоты нот около резонанса пьезо.
#define A6 1760
#define B6 1976
#define C7 2093
#define D7 2349
#define E7 2637
#define F7 2794
#define G7 3136
#define A7 3520
#define B7 3951
#define C8 4186
#define D8 4699

#define Q  280
#define E  140
#define DQ 420
#define QN 450
#define EN 225
#define HN 750

// «Коробейники» (тема Тетриса).
static const note_t s_tetris[] = {
    {E7,Q}, {B6,E}, {C7,E}, {D7,Q}, {C7,E}, {B6,E},
    {A6,Q}, {A6,E}, {C7,E}, {E7,Q}, {D7,E}, {C7,E},
    {B6,DQ},{C7,E}, {D7,Q}, {E7,Q},
    {C7,Q}, {A6,Q}, {A6,Q}, {0,Q},
    {D7,Q}, {F7,E}, {A7,Q}, {G7,E}, {F7,E},
    {E7,DQ},{C7,E}, {E7,Q}, {D7,E}, {C7,E},
    {B6,DQ},{C7,E}, {D7,Q}, {E7,Q},
    {C7,Q}, {A6,Q}, {A6,Q}, {0,Q},
};

// «Катюша» (реконструкция, ля-минор).
static const note_t s_katyusha[] = {
    {E7,EN},{A7,EN},{A7,QN}, {A7,EN},{B7,EN},{C8,QN}, {C8,EN},{B7,EN},{A7,QN}, {0,EN},
    {B7,EN},{D8,EN},{D8,QN}, {D8,EN},{C8,EN},{B7,QN}, {B7,EN},{A7,QN},          {0,EN},
    {E7,EN},{A7,EN},{A7,QN}, {A7,EN},{B7,EN},{C8,QN}, {C8,EN},{B7,EN},{A7,QN}, {0,EN},
    {B7,EN},{D8,EN},{D8,QN}, {D8,EN},{C8,EN},{B7,QN}, {A7,HN},                  {0,QN},
};

// --- Задача и API ------------------------------------------------------------

static void buzzer_task(void *arg)
{
    (void)arg;
    ledc_setup();
    while (true) {
        if (!s_active) {
            tone(false);
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        const note_t *mel = s_tetris;
        size_t count = sizeof(s_tetris) / sizeof(s_tetris[0]);
        if (s_melody == BUZZER_KATYUSHA) {
            mel = s_katyusha;
            count = sizeof(s_katyusha) / sizeof(s_katyusha[0]);
        }

        for (size_t i = 0; i < count && s_active; ++i) {
            play_note(&mel[i]);
        }
        tone(false);
        if (s_active) vTaskDelay(pdMS_TO_TICKS(400));  // пауза перед повтором
    }
}

void buzzer_play(buzzer_melody_t melody)
{
    s_melody = melody;
    s_active = true;
}

void buzzer_stop(void)
{
    s_active = false;
}

void buzzer_init(void)
{
    xTaskCreate(buzzer_task, "buzzer", 2560, NULL, 5, NULL);
}
