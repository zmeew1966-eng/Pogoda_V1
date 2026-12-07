Вот обновлённый **PROJECT_CONTEXT.md** — полный, актуальный, самодостаточный файл контекста проекта:

```markdown
# Pogoda V1 — Контекст проекта (ESP32-S3 станция + ESP32-C3 датчик)

> Единый файл контекста для LLM. Читать первым при старте нового чата.
> Дата фиксации: 2026-12-08 (обновлено после переноса на GitHub)
> Репозитории:
>   - Станция: https://github.com/zmeew1966-eng/Pogoda_V1 (Private)
>   - Датчик:  https://github.com/zmeew1966-eng/ESP32_C3_Sensor (Public)

## 1. Железо и окружение

| | Станция | Датчик |
|---|---|---|
| MCU | ESP32-S3 | ESP32-C3 (rev v0.4) |
| Проект | `C:\Pogoda_V1` | `C:\ESP32_C3_Sensor` |
| Имя сборки | Pogoda_V1 | battery_sensor_c3 |
| COM-порт | COM4 | COM12 |
| Питание | USB/сеть | CR123A (~3.3 В) |
| MAC (STA) | B8:1F:3F:BB:07:44 | C8:DA:29:BF:B5:A8 |
| Периферия | ILI9488 (LVGL), touch, I2S audio | AHT20 (0x38), BMP280 (0x77) |

Сборка/прошивка:
```powershell
cd C:\Pogoda_V1 ; idf.py build ; idf.py -p COM4 flash monitor
cd C:\ESP32_C3_Sensor ; idf.py build ; idf.py -p COM12 flash monitor
```

ESP-NOW работает на **канале 3** (канал домашнего Wi-Fi станции).

## 2. Пины датчика (main.c)

```c
#define PIN_SDA          GPIO_NUM_4
#define PIN_SCL          GPIO_NUM_5
#define BAT_ADC_CH       ADC_CHANNEL_3   // GPIO3, ADC1, ATTEN_DB_12
#define STATUS_LED_GPIO  8               // active LOW (1 = off)
// BOOT button = GPIO9 (input, pull-up) — НЕ RTC GPIO!
#define BMP_ADDR         0x77            // chip id 0xD0 == 0x58
#define AHT_ADDR         0x38
#define DIVIDER_RATIO    2.0f
#define ADC_CALIBRATION  0.989f          // подобрано empirically -> 3.30 V
#define PA_PER_MMHG      133.322368f
```

Формула батареи (даёт ~3.29–3.30 V при реальной 3.301 V):
```c
float v = ((float)raw / 4095.0f) * 3.1f * DIVIDER_RATIO * ADC_CALIBRATION;
```

## 3. Протокол ESP-NOW (`sensor_protocol.h`)

**ВАЖНО: файл существует в 3 копиях, все должны быть идентичны:**
- `C:\Pogoda_V1\components\sensor_manager\include\sensor_protocol.h`
- `C:\Pogoda_V1\components\sensor_receiver\include\sensor_protocol.h`
- `C:\ESP32_C3_Sensor\main\sensor_protocol.h`

Типы сообщений:
```c
SENSOR_MSG_JOIN         = 0x01  // Датчик -> Станция (broadcast, hopping ch 1..13)
SENSOR_MSG_JOIN_ACK     = 0x02  // Станция -> Датчик (len 12)
SENSOR_MSG_DATA         = 0x03  // Датчик -> Станция (len 32?)
SENSOR_MSG_PING         = 0x04  // отладка
SENSOR_MSG_RESET        = 0x05  // Станция -> Датчик: factory reset (len 14)
SENSOR_MSG_SET_INTERVAL = 0x06  // Станция -> Датчик: сменить интервал
```

Структуры (все `__attribute__((packed))`, первые 2 байта — `proto_ver`, `msg_type`):
```c
sensor_join_t          : mac[6], name_hint[], supported_sensors
sensor_join_ack_t      : sensor_id, interval_s, wifi_channel, station_mac[6]
sensor_data_t          : sensor_id, mac[6], boot_cnt, vbat, temp_bmp, temp_aht,
                         humidity, press_mmhg, flags
sensor_reset_t         : target_mac[6], station_mac[6]
sensor_set_interval_t  : target_mac[6], interval_s
```

Константы: `SENSOR_PROTO_VER 1`, `SENSOR_MAX_COUNT 8`,
`SENSOR_DEFAULT_INTERVAL_S 900`, `SENSOR_PAIRING_TIMEOUT_MS 60000`,
`SENSOR_DATA_TIMEOUT_MS (45*60*1000)`.
Пороги CR123A: FULL 3.05 / OK 2.90 / LOW 2.75 / DEAD 2.50.
Флаги: `BMP_OK(1<<0)`, `AHT_OK(1<<1)`, `PAIRING(1<<2)`, `LOW_BAT(1<<3)`.

## 4. Логика датчика — ключевые решения

### 4.1 Deep Sleep (главное для батареи)
Раньше был `vTaskDelay(interval)` → чип бодрствовал, **потребление 88–90 мА постоянно**.
Заменено на:
```c
vTaskDelay(pdMS_TO_TICKS(10000)); /* PATCH_ACTIVE_WINDOW_10S: 10 сек для BOOT reset + RX window */
esp_sleep_enable_timer_wakeup((uint64_t)g_cfg.interval_s * 1000000ULL);
esp_deep_sleep_start();
```
После пробуждения — полный рестарт `app_main()`, конфиг читается из NVS.
Ожидаемое среднее потребление ~0.02 мА → годы от CR123A.

**⚠️ ВАЖНО: GPIO9 (кнопка BOOT) на ESP32-C3 НЕ является RTC GPIO!**
В режиме deep sleep работают только GPIO0-GPIO5. Поэтому кнопка BOOT **не может**
разбудить датчик. Для пробуждения нужно:
- Нажать кнопку **RESET (EN)** на плате (аппаратный сброс через CHIP_PU)
- ИЛИ отключить/включить питание (вынуть батарейку CR123A)

### 4.2 Окно активности 10 секунд (`PATCH_ACTIVE_WINDOW_10S`)
**Текущее состояние:** окно увеличено до 10 секунд для удобства factory reset.
Это даёт время:
- Нажать BOOT 3 секунды для factory reset
- Принять команды от станции (SET_INTERVAL, RESET)
- Прочитать показания датчиков

**⚠️ Временное решение!** Потребление в эти 10 секунд ~88 мА.
Для продакшена нужно:
- Вернуться к 800 мс, ИЛИ
- Реализовать ESP-NOW wake-up (требует доработки станции)

### 4.3 Factory reset — два пути
1. **BOOT (GPIO9) удержание 3 с**:
   - при старте `app_main` (`PATCH_BOOT_HOLD_3S`) → `nvs_flash_erase()` + init
   - в рантайме задача `btn_monitor_task` (prio 2, stack 2048) → erase + `esp_restart()`
   - лог: `BOOT held 3s -> factory reset` / `BOOT held 3s at runtime -> factory reset`
2. **Пакет RESET от станции** (`SENSOR_MSG_RESET`, сверка `target_mac`) → erase + restart.
   Лог: `RESET cmd from station -> factory reset`. **Проверено, работает.**

Обычная перезагрузка/смена батарейки: `Normal boot ... NVS preserved`.

### 4.4 Pairing
Hopping ch 1..13, на каждом: `set_channel` → 20 мс → `esp_now_send(broadcast)` → 300 мс ждём.
После прохода: если ACK нет — `s_pair_tries++`; при 12 попытках (~60 с) → `led_blink(3,200)`
+ `esp_deep_sleep(60 s)`. Иначе retry через 5 с.

### 4.5 КРИТИЧНО: peer станции добавляется после JOIN_ACK
Без этого первая отправка DATA падала с `ESP_ERR_ESPNOW_NOT_FOUND`.
В блоке `if (g_join_ack_received)`: сохранить NVS → `esp_wifi_set_channel(g_cfg.channel)`
→ `esp_now_add_peer(station_mac, channel=g_cfg.channel, ifidx=WIFI_IF_STA)`.

### 4.6 AHT20 — исправленный драйвер (был источник T=0.0 H=0.0)
Причины: читали 7 байт вместо 6 + неверный аргумент команды + отсутствие re-init.
Рабочая версия (`PATCH_AHT_FIX`):
```c
uint8_t cmd[3] = {0xAC, 0x33, 0x00};
ret = aht_wr(cmd, 3);
if (ret != ESP_OK) { /* re-init: {0xBE,0x08,0x00}, 20 мс, повтор trigger */ }
vTaskDelay(pdMS_TO_TICKS(80));
uint8_t d[6];  aht_rd(d, 6);
if (d[0] & 0x80) return false;  // busy
rawH = (d[1]<<12)|(d[2]<<4)|(d[3]>>4);
rawT = ((d[3]&0x0F)<<16)|(d[4]<<8)|d[5];
*h = rawH/1048576.0f*100.0f;  *t = rawT/1048576.0f*200.0f-50.0f;
```
**Подтверждено:** `DATA sent (ID=1 T=30.4 H=36.5 P=754.1 Bat=3.30) -> ESP_OK`

### 4.7 Диагностика I2C при старте (`PATCH_I2C_SCAN`)
```c
for (addr = 0x08; addr < 0x78; addr++)
    if (i2c_master_probe(i2c_bus, addr, 50) == ESP_OK) ESP_LOGI(...);
```
В IDF v6.1 использовать **`i2c_master_probe`**, НЕ `i2c_master_transmit_receive(i2c_bus,...)`
(тот принимает `i2c_master_dev_handle_t`, а не bus — была ошибка компиляции).
Лог: `Found device at 0x38`, `Found device at 0x77`.

### 4.8 Приём SET_INTERVAL в датчике
В `espnow_recv_cb`, ветка перед RESET: сверка `target_mac`, `interval_s >= 10`,
запись `g_cfg.interval_s` + `nvs_set_blob("sensor_cfg","config")` + `led_blink(2,60)`.

## 5. Логика станции

### 5.1 Разделение ответственности
- **`sensor_manager`** — единый источник истины: whitelist (RAM + NVS), имена, состояния.
  API: `init`, `update`, `get_all`, `rename`, `delete`, `enable_pairing`,
  `is_pairing_enabled`, `is_known_mac`, `add`,
  `set_pending_interval`/`get_pending_interval` (добавлено).
- **`sensor_receiver`** — только приём/отправка ESP-NOW, делегирует менеджеру.
  `sensor_receiver_send_reset(mac)`, `sensor_receiver_send_set_interval(mac, interval_s)`.
- **`web_server`** — HTML встроен в C (`R"rawliteral(...)"`), REST API.

### 5.2 `sensor_state_t` (sensor_manager.h)
```c
uint8_t id; uint8_t mac[6]; char name[32];
float temp_aht, humidity, press_mmhg, vbat;
uint8_t flags;
uint32_t last_seen;   // ФАКТИЧЕСКИ тики FreeRTOS (комментарий про Unix — устарел)
bool is_valid;
uint16_t pending_interval_s;  // 0 = нет ожидающей команды
```

### 5.3 Pending-интервал (асинхронная доставка)
1. UI select → `POST /api/sensors/interval {id, interval}` → `set_pending_interval(id, N)`
2. Датчик просыпается, шлёт DATA
3. В `espnow_recv_cb` после `sensor_manager_update()` (`PATCH_SEND_PENDING_INTERVAL`):
   если pending > 0 → `send_set_interval(mac, pending)` → `set_pending_interval(id, 0)`
4. Датчик в окне 10 сек получает, пишет NVS, спит уже с новым интервалом.

### 5.4 Удаление датчика = RESET + delete
`api_delete_sensor_handler` и `api_delete_stale_handler` перед `sensor_manager_delete()`
вызывают `sensor_receiver_send_reset(mac)` — иначе датчик продолжит слать DATA в пустоту.
**Проверено логом:** `Sent RESET to C8:DA:29:BF:B5:A8: ESP_OK` → датчик сбросился.

### 5.5 Возраст данных и «потерянные» датчики
API `/api/sensors` отдаёт `age_s = (xTaskGetTickCount() - last_seen) / configTICK_RATE_HZ`.
UI: под MAC строка «12 мин назад», цвет строки:
- зелёный `#1a3a1a` если age < 50% порога
- жёлтый `#3a3a1a` если age < порога
- красный `#3a1a1a` если age >= порога
Порог настраивается в UI (default 30 мин), кнопка «Удалить потерянные»
→ `POST /api/sensors/delete_stale {min}`. Авто-очистки нет (только по кнопке, по решению владельца).

### 5.6 Веб-интерфейс — улучшения
- **Убраны alert() окна** — заменены на ненавязчивые уведомления `showNotification()`
  (зелёная плашка в правом верхнем углу, исчезает через 2 сек)
- **Добавлен индикатор времени** "Последнее обновление: HH:MM:SS" вверху вкладки датчиков
- **Автообновление каждые 10 секунд** — данные в таблице обновляются автоматически
- **Выпадающий список интервалов** (1, 5, 15, 30, 60 мин) в столбце "Действия"
- **Цветовая индикация строк** по возрасту данных

## 6. REST API станции

| Метод | URI | Назначение |
|---|---|---|
| GET | `/` | HTML страница |
| GET/POST/PUT/DELETE | `/api/stations` | радио-станции |
| GET/POST | `/api/eq` | эквалайзер (5 полос) |
| GET | `/api/sensors` | список + age_s + interval_s |
| POST | `/api/sensors/rename` | `{id,name}` |
| POST | `/api/sensors/delete` | `{id}` + RESET |
| POST | `/api/sensors/pairing` | `{enable}` окно 60 с |
| POST | `/api/sensors/delete_stale` | `{min}` + RESET каждому |
| POST | `/api/sensors/interval` | `{id,interval}` pending |

`config.max_uri_handlers = 16`, `stack_size = 6144`, `lru_purge_enable = true`.

## 7. ТЕКУЩИЙ СТАТУС (честно)

### ✅ Датчик — работает полностью, подтверждено логом
- сборка OK, прошивка OK
- I2C: 0x38 + 0x77 найдены
- T/H/P/Bat корректны: `T=30.4 H=36.5 P=754.1 Bat=3.30`
- DATA → `ESP_OK`
- deep sleep 900 с работает
- BOOT 3 s factory reset работает (через RESET кнопку, не BOOT!)
- RESET от станции работает
- обработчик SET_INTERVAL и PATCH_ACTIVE_WINDOW_10S в коде
- **сквозной тест смены интервала НЕ выполнен** (нужно проверить)

### ✅ Станция — работает полностью, подтверждено логом
- сборка OK, прошивка OK
- веб-интерфейс работает
- все 13 URI зарегистрированы
- возраст данных и цветовая индикация работают
- выпадающий список интервалов работает
- удаление потерянных с отправкой RESET работает
- **сквозной тест смены интервала НЕ выполнен** (нужно проверить)

### ✅ GitHub — проекты перенесены
- `https://github.com/zmeew1966-eng/Pogoda_V1` (Private)
- `https://github.com/zmeew1966-eng/ESP32_C3_Sensor` (Public)
- Файлы `.bak_*`, `.backup_*`, `sdkconfig`, `stations.json` удалены из индекса Git

## 8. ИЗВЕСТНЫЕ БАГИ / ТЕХДОЛГ

1. **🔴 `sensor_manager_set_pending_interval` — вероятно no-op.**
   Реализация делает `sensor_state_t st[MAX_SENSORS]; sensor_manager_get_all(st);`
   (это **копия**!), меняет `st[i].pending_interval_s` и выходит — реальное состояние
   не меняется. Нужно править внутренний статический массив менеджера напрямую
   (по аналогии с `sensor_manager_rename`). **Проверить `sensor_manager.c`.**
2. **🟡 `interval_s` в API = `pending>0 ? pending : 900`** — не реальный интервал датчика.
   Реальный интервал датчик не сообщает в DATA. Добавить поле в `sensor_data_t`
   (потребует пересборки обеих сторон) либо хранить применённое значение на станции.
3. **🟡 `last_seen` в тиках** — после перезагрузки станции возраст считается неверно
   (тики сбрасываются). Комментарий в структуре врёт про Unix timestamp.
4. **🟡 Три копии `sensor_protocol.h`** — рассинхрон ломает протокол молча.
5. **🟢 Окно активности 10 секунд** — временно увеличено для удобства factory reset.
   Для продакшена нужно вернуть 800 мс или реализовать ESP-NOW wake-up.
6. **🟢 GPIO9 (BOOT) не будит из deep sleep** — это архитектурное ограничение ESP32-C3.
   Для пробуждения использовать RESET (EN) или отключение питания.
7. **🟢 При удалении датчика через веб-UI** — если датчик в deep sleep, он может не
   получить RESET сразу. Нужно дождаться следующего пробуждения или сделать
   физический сброс (RESET + BOOT 3 сек).

## 9. ⚠️ ПРАВИЛА РАБОТЫ С POWSHELL (выстрадано, обязательно читать)

Формат работы: **идемпотентный PS-скрипт с патчами и verify**, инлайн в терминал.
Код писать только после согласия владельца.

**Категорически нельзя:**
1. **`` `n `` внутри ОДИНАРНЫХ кавычек** — записывается литерально как backtick+n →
   `error: stray '`' in program`. Много раз ломало файлы.
   Правильно: массив строк `@('line1','line2')` + `-join "`n"` (двойные кавычки!).
2. **Эмодзи (💾 🗑️ ✅) в строках поиска/замены** — консоль их искажает, `.Contains()`
   не находит. Искать по ASCII-фрагментам без эмодзи.
3. **Длинные однострочники (>2000 символов)** — консоль теряет часть вставки.
   Дробить на фазы по 30–50 строк C-кода.
4. **Жадные regex типа `'\{.*?\n\s*\}'` с Singleline** — сносят соседний код
   (так пропали регистрации URI).
5. **Промежуточные .ps1 через here-string** — рвутся/перекодируются.
6. **`-replace 'pat', '$1' + "`n" + 'x'`** — приоритет операторов, ошибка
   «может быть указано только два элемента». Собирать replacement в переменную заранее.

**Обязательно:**
- Каждый патч защищён маркером (`if ($t.Contains('PATCH_X')) { skip }`).
- После патча — блок VERIFY со списком маркеров OK/FAIL.
- Файлы писать `[IO.File]::WriteAllText($p, $t, (New-Object Text.UTF8Encoding($false)))`.
- Читать `[IO.File]::ReadAllText($p, [Text.Encoding]::UTF8)`.
- Большие/сложные правки — **вручную через Блокнот/VS Code** (надёжнее всего,
  проверено: полный main.c датчика был восстановлен именно так).
- Проверять целостность файла после патчей (`total lines`, отсутствие `` `n ``).

## 10. АЛГОРИТМЫ РАБОТЫ С ДАТЧИКОМ

### 10.1 Переподключение удалённого датчика
1. Нажать **RESET** на плате датчика (или вынуть/вставить батарейку)
2. Датчик проснётся, отправит DATA, будет активен 10 секунд
3. В течение 10 секунд **нажать и удерживать BOOT 3 секунды**
4. Сработает `btn_monitor_task` → factory reset → NVS очистится → pairing mode
5. На станции включить "Режим сопряжения" → датчик зарегистрируется заново

### 10.2 Отключение датчика через веб-интерфейс
1. Открыть веб-интерфейс → вкладка "📡 Датчики"
2. Нажать 🗑️ в столбце "Действия"
3. Подтвердить удаление
4. Станция отправит RESET-пакет на MAC датчика
5. Если датчик в окне активности (10 сек) — он получит RESET и сбросится
6. Если датчик в deep sleep — нужно дождаться следующего пробуждения или сделать физический сброс

## 11. Что можно делать дальше (бэклог)

- **🔴 Исправить `sensor_manager_set_pending_interval`** — сделать реальное изменение состояния
- **🟡 Реализовать ESP-NOW wake-up** — для пробуждения спящего датчика
- **🟡 Вернуть окно активности 800 мс** — для экономии батареи (после решения wake-up)
- **🟡 Добавить поле `interval_s` в DATA-пакет** — для отображения реального интервала
- **🟡 "Отложенный RESET"** — станция запоминает MAC в чёрный список и шлёт RESET при следующем контакте
- **🟢 Экран датчиков на LVGL-дисплее станции** (сейчас только веб)
- **🟢 Индикация LOW_BAT на LED датчика** + предупреждение в UI
- **🟢 История показаний / графики** (NVS или SD)
- **🟢 Cleanup `.bak` файлов** — уже сделан частично, проверить полноту
- **🟢 Второй датчик** (система держит до 8)
```

Сохраните этот файл как `C:\Pogoda_V1\docs\PROJECT_CONTEXT.md` (кодировка UTF-8). Теперь это полная база знаний проекта — можно загружать в любой новый чат и продолжать работу. 🚀