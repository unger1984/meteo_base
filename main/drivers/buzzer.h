#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// Мелодии будильника (номер совпадает с настройкой «Мелодия»).
typedef enum {
    BUZZER_TETRIS   = 1,   // «Коробейники»
    BUZZER_KATYUSHA = 2,   // «Катюша»
} buzzer_melody_t;

// Поднимает зуммер на GPIO4 (LEDC) и фоновую задачу проигрывания.
void buzzer_init(void);

// Начать играть выбранную мелодию по кругу (пока не вызван buzzer_stop).
void buzzer_play(buzzer_melody_t melody);

// Остановить проигрывание (тишина).
void buzzer_stop(void);

#ifdef __cplusplus
}
#endif
