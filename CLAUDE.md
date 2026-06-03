# CLAUDE.md

Guidance for working on this project.

**Communication & code comments: write in Russian.** This file and project
rules are in English, but replies to the user and comments in source code must
be in Russian.

## What this is

Firmware for a weather station on **ESP32** (30-pin DevKit, CH340). Real-time
clock (DS3231), temperature, OLED display with an encoder-driven screen
carousel, alarm clock, Wi-Fi (AP captive portal **or** STA client) with a
password-protected web UI. Remote ESP-NOW sensor nodes (ESP32-C3) report
temp/humidity/pressure and sleep between sends; the base replies with each node's
sleep interval (bidirectional).

## Repository layout (monorepo)

The main board plus per-node projects. Each node is its own ESP-IDF project in a
flat folder named after it (no `node`/`nodes` prefix). In VSCode use a multi-root
workspace (switch the active project with the "ESP-IDF: Pick a workspace folder"
command):

| Folder | Target | Contents |
|--------|--------|----------|
| `base/` | ESP32 | main board: display, RTC, UI, Wi-Fi, web, ESP-NOW receiver — the bulk of the code |
| `remote-temp/` | ESP32-C3 | node: outdoor temp/humidity/pressure sensor (AHT20+BMP280), ESP-NOW sender, deep sleep |
| `common/` | — | shared code for base + nodes: the ESP-NOW protocol (`espnow_proto.h`) |

More nodes get their own sibling folders (`indoor/`, etc.). Repo-level
`README.md`, `CLAUDE.md`, `docs/` stay at root. Each project has its own
`sdkconfig`/target; run `idf.py set-target esp32c3` once in a C3 node folder.
`common/` is pulled into both firmwares via `EXTRA_COMPONENT_DIRS ../common`.

## Build & flash

- **Do NOT build or flash from the terminal.** The user builds and flashes
  themselves via the VSCode "flame" button (ESP-IDF extension). Only edit code.
- Stack: **ESP-IDF v6.0.1** via EIM. If a build is genuinely needed to verify,
  activate with `source ~/.espressif/tools/activate_idf_v6.0.1.sh`.
- clangd red squiggles (`sys/features.h not found`, unknown types, etc.) are a
  stale editor index, NOT build errors. Ignore them.

## Language split (C/C++ hybrid)

- **C** — peripheral drivers: `drivers/` (blink, buzzer, ds3231, encoder),
  `bus/i2c_bus`, `display/display.c` (U8g2 engine), `net/captive_portal`.
- **C++** — UI layer: `programs/` (programs, manager, settings), `main.cpp`.
- C headers are wrapped in `extern "C"` guards; `app_main` is `extern "C"`.
  Exceptions/RTTI are disabled (IDF default).

## `base/main/` layout

| Folder | Contents |
|--------|----------|
| `bus/` | I2C buses (two: sensors I2C0, display I2C1) |
| `drivers/` | C peripheral drivers |
| `display/` | U8g2 engine only (`display.c/.h`) |
| `programs/` | C++ layer: `Program`, `ProgramManager`, programs, settings, `wifi_screen`, `text_editor` |
| `net/` | Wi-Fi manager (`captive_portal`: AP captive portal + STA client + scan), web API (`web_api`), `www/` |

## UI architecture

- **`Program`** (`programs/program.hpp`) — a carousel unit: `draw`,
  `handleInput` (true = consumed), `tick` (background), `isBusy`, `inAutocycle`,
  `reachableManually`, `enabled`, `onShow/onHide`. State lives in object fields.
- **`ProgramManager`** (global `g_programs`) — carousel: slide animation,
  auto-cycle (skips `!inAutocycle`/`!enabled`), manual scrolling, input routing,
  background `tick()`, focus capture (`requestFocus`/`releaseFocus` — alarm).
  The manager knows nothing about specific programs.
- Programs: `ClockProgram`, `TempProgram`, `SettingsProgram`, `AlarmProgram`.
- **Settings** are declarative (`Setting` field list → editor + NVS;
  `programs/setting.hpp`, `settings_nvs`). NVS is written rarely (only on exit
  from edit mode) — flash wear is a non-issue. Never write time/temperature to NVS.
  Editing is two-level; `SettingType::Action` items open a nested sub-screen.
- **Wi-Fi** is a `WifiScreen` nested inside `SettingsProgram` (not a carousel
  program); the web API (`net/web_api`) mirrors it as the single source of truth.
  Reusable encoder editors: `TextEditor`, `IpEditor`, `StaticIpEditor`.

## Conventions

- **State pinouts strictly by the labels printed on the user's board**
  (`D21`, `S1`, `+`, `−`, etc.), without alternative names in parentheses.
  Current pinout is in `docs/PINOUT.md` — keep it up to date.
- Component dependencies: use **registry** (cjson, button, knob) or **vendored**
  under `components/` (u8g2) only. Do NOT use `git:` component dependencies —
  the manager's cache breaks intermittently and fails the build after full clean.
- Match the existing style of each file (comments, naming, idioms).
