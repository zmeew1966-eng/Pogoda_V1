# Структура проекта Pogoda_V1

Обновлено: 2026-12-01 21:43

## components/
| Компонент | Назначение |
|---|---|
| ui | LVGL: главный экран, оверлеи, пикер городов, оповещения |
| alert_client | HTTP-клиент МЧС (CAP) |
| owm_client | OpenWeatherMap API |
| space_weather | Kp-индекс |
| wifi_manager | WiFi |
| audio_player | Аудио (I2S) |
| station_store | NVS хранилище |
| display | ILI9488 (SPI2) |
| touch | XPT2046 (SPI3) |
| web_server | HTTP сервер |
| xray_client | Рентген Солнца |

## components/ui/ — ключевые файлы
| Файл | Назначение |
|---|---|
| ui.c | Главный экран |
| ui_alerts.c | Оповещения МЧС |
| ui_city_picker.c | Пикер городов |
| city_list.c | База 120 городов |
| ui_chart.c | Графики |
| ui_kp.c | Kp-индекс |
| ui_aqi.c | AQI |

## Экран 480x320
| Блок | Размер |
|---|---|
| top | 45 px |
| hero | 93 px |
| cards | 144 px |
| Иконка оповещений | 32x32, сдвиг -27 |
| Алфавит | 26 букв, 46x42 |
