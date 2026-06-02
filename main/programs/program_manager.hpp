#pragma once

#include <cstdint>
#include "program.hpp"

// Менеджер программ: карусель с автопрокруткой и плавным слайдом, ручное
// листание энкодером, маршрутизация ввода активной программе. Программы,
// «занятые» своим режимом (isBusy), замораживают автопрокрутку; программы
// вне автоцикла (inAutocycle == false) пропускаются при автосмене, но
// доступны вручную.
class ProgramManager {
public:
    // Зарегистрировать программу (порядок = порядок в карусели).
    void add(Program *p);
    // Запустить фоновые задачи (отрисовка + tick).
    void start();

    // Ввод от энкодера (вызывать из колбэка энкодера).
    void onRotate(int dir);   // +1 вправо, -1 влево
    void onClick();
    void onLongPress();

    // Интервал автопрокрутки в секундах (из настроек).
    void setAutoSwitchSec(int sec);

    // Форсировать показ программы (будильник при срабатывании) и отпустить.
    // Пока программа в фокусе — автопрокрутка/листание заблокированы.
    void requestFocus(Program *p);
    void releaseFocus();

private:
    static constexpr int MAX_PROGRAMS = 16;

    Program          *programs_[MAX_PROGRAMS] = {};
    int               count_ = 0;
    int               cur_ = 0;
    volatile int      pending_ = 0;        // отложенный сдвиг карусели
    Program *volatile pendingFocus_ = nullptr;  // запрос фокуса (из tick-задачи)
    Program          *focused_ = nullptr;  // программа в фокусе (звонит будильник)
    volatile bool     pendingHome_ = false;// запрос вернуться на домашний экран
    uint32_t          lastReqMs_ = 0;      // антидребезг поворота
    uint32_t          lastSwitchMs_ = 0;   // отсчёт автопрокрутки
    uint32_t          autoSwitchMs_ = 5000;// интервал автопрокрутки (настраивается)

    bool rotateOk();
    int  indexOf(Program *p) const;
    int  stepIndex(int from, int dir, bool autoOnly) const;
    void animateSlide(u8g2_t *u, int next, int dir);
    void renderTask();
    void tickTask();
    static void renderTramp(void *arg);
    static void tickTramp(void *arg);
};

// Глобальный экземпляр (создаётся при старте программы).
extern ProgramManager g_programs;
