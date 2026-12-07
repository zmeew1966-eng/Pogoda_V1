# Структура станции — C:\Pogoda_V1 (ESP32-S3)

> Исключены из дерева: `build/`, `managed_components/`, `.git/`, `node_modules/`
> Дата: 2026-12-08

## Корень

```
CMakeLists.txt              # project(Pogoda_V1)
partitions.csv              # таблица разделов
sdkconfig / sdkconfig.defaults
dependencies.lock
idf_component.yml (в main/)
stations.json               # список радио-станций (данные)
set_pogoda_secrets.ps1      # установка API-ключей в env
Pogoda_V1.c                 # ⚠️ ДУБЛЬ main/Pogoda_V1.c — мусор
project_structure_v20_20261125.txt
build_v22_patchA_B.log
cleanup_log_*.txt           # 3 файла, мусор
deepseek_json_v18/v21/v22*.json  # архив LLM-сессий
```

## main/
```
Pogoda_V1.c                 # app_main: init wifi/display/touch/ui/audio,
                            # запуск sensor_receiver, web_server, LVGL timer
CMakeLists.txt
idf_component.yml
Kconfig.projbuild           # секреты/API-ключи через menuconfig
```
В логе виден цикл `lv_timer_handler #N stack_hwm=27292 words` — LVGL крутится
в основном таске, есть мониторинг стека.

## components/ — 15 компонентов

### Связь с датчиками (наш фокус)
```
sensor_manager/
  include/sensor_manager.h      # sensor_state_t (+pending_interval_s), API
  include/sensor_protocol.h     # КОПИЯ 1 из 3 — синхронизировать!
  sensor_manager.c              # whitelist RAM+NVS, set/get_pending_interval
  CMakeLists.txt

sensor_receiver/
  include/sensor_receiver.h     # send_reset, send_set_interval (+stdint/esp_err)
  include/sensor_protocol.h     # КОПИЯ 2 из 3
  sensor_receiver.c             # espnow_recv_cb: JOIN/DATA,
                                # PATCH_SEND_PENDING_INTERVAL после update
  CMakeLists.txt
```
Зависимости CMake: `web_server` REQUIRES `sensor_manager` + `sensor_receiver`;
`sensor_receiver` REQUIRES `sensor_manager`.

### Веб и данные
```
web_server/
  include/web_server.h
  web_server.c              # ⚠️ ГЛАВНЫЙ ФАЙЛ ПРАВОК. HTML+CSS+JS внутри
                            # R"rawliteral(...)"; 13 URI; sensor API
  CMakeLists.txt            # REQUIRES sensor_receiver (добавлено вручную)

station_store/              # NVS-хранилище радио-станций (name/url CRUD)
wifi_manager/               # STA подключение, переподключение
```

### Сеть / внешние API
```
owm_client/                 # OpenWeatherMap
alert_client/               # метео-предупреждения (регион 'Москв'),
                            # много .bak — компонент активно правился
space_weather/              # Kp-индекс, солнечная активность
xray_client/                # рентген-фон Солнца (GOES)
```

### UI / железо
```
display/                    # ILI9488 через esp_lcd, SPI, flush-логи
touch/                      # тачскрин
audio_player/               # I2S MP3/AAC поток + 5-полосный EQ
                            # (get_eq_band/set_eq_band используются web_server)
lv_mem_custom/              # кастомный аллокатор LVGL

ui/
  ui.c                      # главный экран, layout, навигация
  ui_alerts.c               # экран предупреждений
  ui_aqi.c                  # качество воздуха
  ui_brightness.c           # яркость
  ui_chart.c                # графики
  ui_city_picker.c          # выбор города (+ дубль .h в корне ui/)
  ui_kp.c                   # Kp-карточки
  ui_radio.c                # список радио (ui_radio_refresh_list вызывается
                            #   из web_server через lv_async_call)
  ui_space_buri.c           # магнитные бури
  ui_space_month.c          # месячная статистика
  ui_space_sun.c            # солнце
  ui_brightness.c
  city_list.c / city_list.h # база городов
  include/                  # ui.h, ui_alerts.h, ui_aqi.h, ui_brightness.h,
                            # ui_chart.h, ui_city_picker.h, ui_fonts.h,
                            # ui_icons.h, ui_kp.h, ui_radio.h,
                            # ui_space_buri.h, ui_space_month.h, ui_space_sun.h
  fonts/                    # LVGL-шрифты .c (Montserrat 12..48, bold 48/80,
                            # JetBrains Mono 14/18/24, FA Solid 16..48)
    _sources/               # исходные .ttf/.otf
    _bak_compressed/        # архив сжатых версий
    _bak_before_v16_restore/
```

## docs/
```
journal.md                  # рабочий журнал (есть 2 .backup)
project_report.md
project_structure.md        # старая версия этого документа
PROJECT_CONTEXT.md          # ← создать (главный контекст)
STATION_STRUCTURE.md        # ← этот файл
SENSOR_STRUCTURE.md         # ← создать
```

## scripts/
```
rebuild_fonts.ps1           # перегенерация LVGL-шрифтов
```

## Технический долг по структуре

1. **~120 `.bak_*` / `.backup_*` файлов** — в `backups/`, `components/ui/`,
   `alert_client/`, `owm_client/`, `space_weather/`. Удалить, добавить в `.gitignore`:
   ```
   *.bak_*
   *.backup_*
   build/
   managed_components/
   sdkconfig
   ```
2. **`Pogoda_V1.c` в корне** дублирует `main/Pogoda_V1.c` — удалить корневой.
3. **`ui_city_picker.h`** лежит и в `ui/`, и в `ui/include/` — оставить один (include/).
4. **Три `sensor_protocol.h`** — рассмотреть вынос в общий компонент `sensor_proto`.
5. Корневые `.log`, `cleanup_log_*.txt`, `deepseek_json_*.json` — в архив или удалить.