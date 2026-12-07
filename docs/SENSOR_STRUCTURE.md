# Структура датчика — C:\ESP32_C3_Sensor (ESP32-C3)

> Дата: 2026-12-08. Проект предельно плоский: один .c + один .h.

## Дерево

```
C:\ESP32_C3_Sensor\
├── CMakeLists.txt          # project(battery_sensor_c3), target esp32c3
├── sdkconfig               # сгенерирован (не коммитить)
├── sdkconfig.defaults      # базовые настройки
└── main\
    ├── CMakeLists.txt      # idf_component_register(SRCS "main.c" INCLUDE_DIRS ".")
    ├── main.c              # ВСЯ логика датчика (~350 строк)
    └── sensor_protocol.h   # КОПИЯ 3 из 3 — синхронизировать со станцией!
```

Нет `components/`, нет `managed_components/`, нет внешних зависимостей
кроме ESP-IDF v6.1.

## Используемые компоненты IDF

```
freertos (FreeRTOS.h, task.h)
driver/i2c_master.h         # новый I2C master API (v6.x): i2c_new_master_bus,
                            # i2c_master_bus_add_device, i2c_master_probe
driver/gpio.h
esp_adc/adc_oneshot.h       # adc_oneshot_new_unit / config_channel / read
esp_wifi.h, esp_now.h, esp_mac.h
esp_netif.h, esp_event.h    # через esp_netif_init + event_loop_create_default
nvs_flash.h, nvs.h
esp_system.h                # esp_restart
esp_sleep.h                 # esp_deep_sleep_start / enable_timer_wakeup
esp_log.h
```
⚠️ `esp_sleep.h` был забыт при восстановлении файла → `implicit declaration of
esp_deep_sleep`. Проверять наличие при любых правках сна.

## Карта main.c (порядок определений)

```
1.  includes + #defines (пины, адреса, калибровки, STATUS_LED_GPIO 8)
2.  typedef sensor_config_t { station_mac[6], sensor_id, interval_s,
                              channel, is_configured }
3.  globals: g_cfg, g_join_ack_received (volatile), g_boot_cnt, my_mac[6],
             i2c_bus, bmp_dev, aht_dev, adc1_handle, cal (bmp_cal_t), t_fine
4.  bmp_rd / bmp_wr                     — I2C регистры BMP280
5.  led_init / led_blink                — PATCH_LED_GPIO8, active LOW
6.  btn_monitor_task                    — runtime BOOT-hold 3 s
7.  bmp_init                            — id 0x58, калибровка 24 байта с 0x88,
                                          soft reset 0xE0=0xB6
8.  bmp_temp_x100 / bmp_press_q248      — целочисленные формулы Bosch
9.  aht_wr / aht_rd / aht_init / aht_read  — PATCH_AHT_FIX (6 байт, re-init)
10. read_battery_voltage                — ADC + DIVIDER_RATIO + ADC_CALIBRATION
11. i2c scan (в app_main)               — PATCH_I2C_SCAN, i2c_master_probe
12. espnow_recv_cb                      — RX-лог, JOIN_ACK, SET_INTERVAL, RESET
13. app_main:
      NVS init (erase при NO_FREE_PAGES/NEW_VERSION)
      led_init + GPIO9 input pull-up + xTaskCreate(btn_monitor_task)
      BOOT-hold 3 s check               — PATCH_BOOT_HOLD_3S
      esp_netif_init / event_loop / wifi STA start / read_mac
      esp_now_init + register_recv_cb
      I2C bus (SDA4/SCL5, 100 kHz, internal pullup) + bmp_dev + aht_dev
      ADC1 unit + channel 3, ATTEN_DB_12
      i2c scan, bmp_init, aht_init (+100 мс)
      NVS load "sensor_cfg"/"config"
      add broadcast peer (channel 0 = follow interface)
      if configured: set_channel + add station peer
      while(1):
        if !configured → PAIRING (hopping 1..13, 12 tries → deep sleep 60 s)
                         при ACK: save NVS + set_channel + add station peer
        else → собрать DATA (BMP forced 0xF4=0x25, 70 мс; AHT; Vbat)
               esp_now_send → лог
               PATCH_RX_WINDOW 800 мс
               esp_sleep_enable_timer_wakeup(interval_s * 1e6)
               esp_deep_sleep_start()
```

## NVS

| Namespace | Key | Тип | Содержимое |
|---|---|---|---|
| `sensor_cfg` | `config` | blob | `sensor_config_t` целиком |

Стирается при: BOOT-hold 3 s (старт/рантайм), пакете RESET от станции.
Сохраняется при: обычном рестарте, смене батарейки, пробуждении из deep sleep.

## Маркеры патчей (для идемпотентных скриптов)

```
PATCH_LED_GPIO8               — LED на GPIO8
PATCH_BTN_MONITOR             — runtime-задача кнопки
PATCH_BOOT_HOLD_3S            — factory reset при старте
PATCH_RX_RESET / SENSOR_MSG_RESET
PATCH_PAIRING_WINDOW_60S      — s_pair_tries >= 12
PATCH_ADD_PEER_AFTER_JOIN     — критично, иначе ESP_ERR_ESPNOW_NOT_FOUND
PATCH_DEEP_SLEEP              — esp_deep_sleep_start вместо vTaskDelay
PATCH_RX_WINDOW               — 800 мс приёма перед сном
PATCH_AHT_FIX                 — 6 байт + re-init + диагностика
PATCH_AHT_DELAY               — 100 мс после aht_init
PATCH_I2C_SCAN                — i2c_master_probe при старте
PATCH_RX_LOG_ALL              — лог всех входящих (отладка, можно убрать)
PATCH_BAT_CALIB / FINAL       — ADC_CALIBRATION 0.989
SENSOR_MSG_SET_INTERVAL       — обработчик смены интервала
```

Verify-однострочник:
```powershell
$c=[IO.File]::ReadAllText("C:\ESP32_C3_Sensor\main\main.c")
foreach($m in @('SENSOR_MSG_SET_INTERVAL','PATCH_RX_WINDOW','PATCH_AHT_FIX','PATCH_I2C_SCAN','esp_deep_sleep_start','esp_sleep.h','void app_main','btn_monitor_task')){
  if($c.Contains($m)){"OK   $m"}else{"FAIL $m"}}
"lines: " + (Get-Content "C:\ESP32_C3_Sensor\main\main.c").Count
if($c.Contains('`n')){"⚠️ НАЙДЕНЫ ЛИТЕРАЛЬНЫЕ backtick-n — файл сломан!"}
```

## Эталонный лог здорового датчика

```
SENSOR: Starting Sensor Node...
SENSOR: Normal boot (battery change or power-on). NVS preserved.
SENSOR: My MAC: C8:DA:29:BF:B5:A8
SENSOR: Scanning I2C bus...
SENSOR:   Found device at 0x38
SENSOR:   Found device at 0x77
SENSOR: Config loaded from NVS: ID=1 Int=900s
SENSOR: Add broadcast peer: ESP_OK
SENSOR: Wi-Fi channel set to 3 to match station
SENSOR: Add station peer: ESP_OK (MAC: B8:1F:3F:BB:07:44)
SENSOR: DATA sent (ID=1 T=30.4 H=36.5 P=754.1 Bat=3.30) -> ESP_OK
SENSOR: Entering deep sleep for 900 seconds
```

## История проблем (не повторять)

| Симптом | Причина | Решение |
|---|---|---|
| 88–90 мА постоянно | `vTaskDelay` вместо сна | deep sleep + timer wakeup |
| `ESP_ERR_ESPNOW_NOT_FOUND` | peer станции не добавлен после JOIN_ACK | add_peer в блоке ACK |
| T=0.0 H=0.0 | AHT20: 7 байт вместо 6, нет re-init | PATCH_AHT_FIX |
| Bat 2.48 / 3.10 / 3.55 V | не та Vref/калибровка | 3.1 V × 2.0 × 0.989 |
| `app_main not found`, каша в файле | PS-патчи с `` `n `` и обрывы вставки | восстановление вручную через Блокнот |
| `implicit esp_deep_sleep` | нет `esp_sleep.h` | добавить include |
| `i2c_master_transmit_receive(i2c_bus,...)` | неверный тип хендла | `i2c_master_probe(bus, addr, ms)` |

**Файл main.c ни в коем случае не править длинными PS-однострочниками.**
Только короткие точечные патчи (маркер + verify) или полная замена через редактор.