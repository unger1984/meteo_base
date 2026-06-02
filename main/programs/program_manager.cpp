/*
 * Менеджер программ: фоновая задача отрисовки крутит карусель (автопрокрутка
 * + плавный слайд), вторая задача периодически дёргает tick() всех программ.
 * Ввод энкодера сначала предлагается активной программе; если она его не
 * поглотила — вращение листает карусель.
 */
#include "program_manager.hpp"

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"

extern "C" {
#include "display.h"
}

namespace {

constexpr uint32_t STATIC_FRAME_MS   = 250;   // обновление статичного экрана
constexpr int      SLIDE_STEP_PX     = 8;     // сдвиг за кадр анимации
constexpr uint32_t SLIDE_FRAME_MS    = 5;     // пауза между кадрами слайда
constexpr uint32_t ROTATE_DEBOUNCE_MS = 80;   // антидребезг поворота
constexpr uint32_t EDIT_FRAME_MS     = 40;    // частая перерисовка в busy-режиме
constexpr uint32_t TICK_PERIOD_MS    = 300;   // период фонового tick()

uint32_t now_ms() { return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS); }

}  // namespace

ProgramManager g_programs;

void ProgramManager::add(Program *p)
{
    if (count_ < MAX_PROGRAMS) programs_[count_++] = p;
}

void ProgramManager::setAutoSwitchSec(int sec)
{
    if (sec > 0) autoSwitchMs_ = (uint32_t)sec * 1000;
}

void ProgramManager::requestFocus(Program *p) { pendingFocus_ = p; }

void ProgramManager::releaseFocus()
{
    focused_ = nullptr;
    pendingHome_ = true;   // после отпускания фокуса вернуться на домашний экран
}

int ProgramManager::indexOf(Program *p) const
{
    for (int i = 0; i < count_; ++i) if (programs_[i] == p) return i;
    return -1;
}

bool ProgramManager::rotateOk()
{
    uint32_t t = now_ms();
    if (t - lastReqMs_ < ROTATE_DEBOUNCE_MS) return false;
    lastReqMs_ = t;
    return true;
}

void ProgramManager::onRotate(int dir)
{
    if (count_ == 0 || !rotateOk()) return;
    InputEvent ev = (dir > 0) ? InputEvent::RotateCW : InputEvent::RotateCCW;
    if (programs_[cur_]->handleInput(ev)) return;   // программа забрала ввод себе
    pending_ = dir;                                 // иначе листаем карусель
}

void ProgramManager::onClick()
{
    if (count_ > 0) programs_[cur_]->handleInput(InputEvent::Click);
}

void ProgramManager::onLongPress()
{
    if (count_ > 0) programs_[cur_]->handleInput(InputEvent::LongPress);
}

// Ищет следующий подходящий индекс в направлении dir. autoOnly — учитывать
// только программы автоцикла; иначе — доступные вручную.
int ProgramManager::stepIndex(int from, int dir, bool autoOnly) const
{
    if (count_ == 0) return from;
    int n = from;
    for (int i = 0; i < count_; ++i) {
        n = (n + dir + count_) % count_;
        if (n == from) break;
        if (!programs_[n]->enabled()) continue;   // выключенные пропускаем
        bool ok = autoOnly ? programs_[n]->inAutocycle() : programs_[n]->reachableManually();
        if (ok) return n;
    }
    return from;
}

void ProgramManager::animateSlide(u8g2_t *u, int next, int dir)
{
    for (int off = 0; off <= 128; off += SLIDE_STEP_PX) {
        int cur_x = (dir > 0) ? -off : off;
        int nxt_x = (dir > 0) ? (128 - off) : (off - 128);
        u8g2_ClearBuffer(u);
        programs_[cur_]->draw(u, cur_x);
        programs_[next]->draw(u, nxt_x);
        u8g2_SendBuffer(u);
        vTaskDelay(pdMS_TO_TICKS(SLIDE_FRAME_MS));
    }
}

void ProgramManager::renderTask()
{
    u8g2_t *u = display_u8g2();
    lastSwitchMs_ = now_ms();

    while (true) {
        if (count_ == 0) { vTaskDelay(pdMS_TO_TICKS(100)); continue; }

        // Запрос фокуса (будильник зазвонил) — переключаемся на программу.
        if (pendingFocus_) {
            Program *p = pendingFocus_;
            pendingFocus_ = nullptr;
            int fi = indexOf(p);
            if (fi >= 0 && fi != cur_) {
                programs_[cur_]->onHide();
                animateSlide(u, fi, +1);
                cur_ = fi;
                programs_[cur_]->onShow();
            }
            focused_ = p;
            lastSwitchMs_ = now_ms();
        }

        // Возврат на домашний экран (часы, индекс 0) — напр. после выключения будильника.
        if (pendingHome_) {
            pendingHome_ = false;
            if (cur_ != 0 && count_ > 0) {
                programs_[cur_]->onHide();
                animateSlide(u, 0, -1);
                cur_ = 0;
                programs_[cur_]->onShow();
            }
            lastSwitchMs_ = now_ms();
        }

        // Текущая программа выключилась (напр. будильник отключили) — уходим.
        if (!programs_[cur_]->enabled()) {
            int n = stepIndex(cur_, +1, false);
            if (n != cur_) cur_ = n;
        }

        Program *act = programs_[cur_];

        // Программа в своём режиме: автопрокрутка заморожена, частая перерисовка.
        if (act->isBusy()) {
            u8g2_ClearBuffer(u);
            act->draw(u, 0);
            u8g2_SendBuffer(u);
            lastSwitchMs_ = now_ms();
            vTaskDelay(pdMS_TO_TICKS(EDIT_FRAME_MS));
            continue;
        }

        int dir = pending_;
        pending_ = 0;
        bool isAuto = false;
        if (dir == 0 && (now_ms() - lastSwitchMs_) >= autoSwitchMs_) {
            dir = +1;
            isAuto = true;
        }

        if (dir != 0) {
            int next = stepIndex(cur_, dir, isAuto);
            if (next != cur_) {
                act->onHide();
                animateSlide(u, next, dir);
                cur_ = next;
                programs_[cur_]->onShow();
            }
            lastSwitchMs_ = now_ms();
        } else {
            u8g2_ClearBuffer(u);
            act->draw(u, 0);
            u8g2_SendBuffer(u);
            vTaskDelay(pdMS_TO_TICKS(STATIC_FRAME_MS));
        }
    }
}

void ProgramManager::tickTask()
{
    while (true) {
        for (int i = 0; i < count_; ++i) programs_[i]->tick();
        vTaskDelay(pdMS_TO_TICKS(TICK_PERIOD_MS));
    }
}

void ProgramManager::renderTramp(void *arg) { static_cast<ProgramManager *>(arg)->renderTask(); }
void ProgramManager::tickTramp(void *arg)   { static_cast<ProgramManager *>(arg)->tickTask(); }

void ProgramManager::start()
{
    // Отрисовку/реакцию на энкодер пиним на APP-ядро (1), чтобы Wi-Fi/HTTP
    // (ядро 0) не отнимал у неё процессор при активном веб-трафике — иначе
    // карусель «залипает» на пару секунд, когда открыта веб-страница.
    xTaskCreatePinnedToCore(renderTramp, "screens", 4096, this, 6, nullptr, 1);
    xTaskCreatePinnedToCore(tickTramp,   "prog_tick", 3072, this, 4, nullptr, 1);
}
