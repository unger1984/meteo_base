#pragma once

#ifdef __cplusplus
extern "C" {
#endif

// События поворотного энкодера с кнопкой.
typedef enum {
    ENCODER_CW,          // поворот по часовой (вправо)
    ENCODER_CCW,         // поворот против часовой (влево)
    ENCODER_CLICK,       // короткое нажатие кнопки
    ENCODER_LONG_PRESS,  // длинное нажатие (удержание)
} encoder_event_t;

// Колбэк события. Вызывается из задачи энкодера (не из ISR).
typedef void (*encoder_cb_t)(encoder_event_t ev);

// Запускает энкодер: PCNT на вращение (S1/S2) + опрос кнопки (KEY) и
// фоновую задачу, которая шлёт события в колбэк.
void encoder_start(encoder_cb_t cb);

#ifdef __cplusplus
}
#endif
