#include "nvs.h"
#include "wifi_manager.h"

#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_log.h"
#include "esp_netif.h"
#include "freertos/FreeRTOS.h"
#include "freertos/event_groups.h"
#include <string.h>

static const char *TAG = "WIFI";

#define WIFI_CONNECTED_BIT BIT0
#define WIFI_FAIL_BIT      BIT1
#define WIFI_MAX_RETRY     5

static EventGroupHandle_t s_events;
static bool   s_connected = false;
static bool   s_has_creds = false;
static volatile bool s_scanning = false;
static volatile bool s_user_connecting = false;
static int8_t s_rssi      = 0;
static int    s_retry     = 0;

/* Объявляем функцию из компонента ui, чтобы не ломать CMake цикличностью */
extern void ui_show_pass_error(void);
extern void ui_wifi_connect_success(void);
static void wifi_evt(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        if (s_has_creds) {
            esp_wifi_connect();
        } else {
            ESP_LOGI(TAG, "STA start: no creds, skip connect");
        }
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        wifi_event_sta_disconnected_t *disc = (wifi_event_sta_disconnected_t *)data;
        s_connected = false;
        ESP_LOGI(TAG, "Disconnected, reason: %d", disc->reason);

        /* Если роутер отклонил пароль (ошибка авторизации) */
        if (disc->reason == WIFI_REASON_AUTH_FAIL || disc->reason == WIFI_REASON_4WAY_HANDSHAKE_TIMEOUT || disc->reason == WIFI_REASON_ASSOC_FAIL) {
            if (s_user_connecting) {
                ui_show_pass_error();
                s_user_connecting = false; /* Показываем ошибку только 1 раз */
            }
        }

        if (s_scanning) {
            ESP_LOGI(TAG, "Disconnected during scan, hold retry");
            return;
        }
        if (s_has_creds && s_retry < WIFI_MAX_RETRY) {
            esp_wifi_connect();
            s_retry++;
            ESP_LOGW(TAG, "Retry %d/%d", s_retry, WIFI_MAX_RETRY);
        } else {
            s_retry = 0;
            xEventGroupSetBits(s_events, WIFI_FAIL_BIT);
            if (s_has_creds) {
                ESP_LOGE(TAG, "Connect failed after %d retries", WIFI_MAX_RETRY);
            } else {
                ESP_LOGI(TAG, "Disconnected, no creds, stop retry");
            }
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        ESP_LOGI(TAG, "Got IP: " IPSTR, IP2STR(&ev->ip_info.ip));
        s_retry     = 0;
        s_connected = true;
        xEventGroupSetBits(s_events, WIFI_CONNECTED_BIT);
        ui_wifi_connect_success();
    }
}

esp_err_t wifi_manager_init(void)
{
    s_events = xEventGroupCreate();
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));

    esp_event_handler_instance_t h_wifi, h_ip;
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_evt, NULL, &h_wifi));
    ESP_ERROR_CHECK(esp_event_handler_instance_register(
        IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_evt, NULL, &h_ip));

    /* --- Приоритет: NVS user creds > Kconfig (только first boot) --- */
    char ssid[33] = {0};
    char pass[65] = {0};
    bool have_creds = false;
    uint8_t boot_skip = 0;

    nvs_handle_t hn;
    if (nvs_open("wifi_cfg", NVS_READONLY, &hn) == ESP_OK) {
        size_t len = sizeof(ssid);
        if (nvs_get_str(hn, "ssid", ssid, &len) == ESP_OK && ssid[0]) {
            len = sizeof(pass);
            if (nvs_get_str(hn, "pass", pass, &len) != ESP_OK) pass[0] = 0;
            have_creds = true;
        }
        uint8_t v = 0;
        if (nvs_get_u8(hn, "boot_skip", &v) == ESP_OK) boot_skip = v;
        nvs_close(hn);
    }

    if (have_creds) {
        ESP_LOGI(TAG, "boot: NVS creds ssid='%s'", ssid);
    } else if (boot_skip == 0) {
        strncpy(ssid, CONFIG_POGODA_WIFI_SSID, sizeof(ssid) - 1);
        strncpy(pass, CONFIG_POGODA_WIFI_PASSWORD, sizeof(pass) - 1);
        have_creds = (ssid[0] != 0);
        ESP_LOGI(TAG, "boot: Kconfig fallback ssid='%s'", ssid);
    } else {
        ESP_LOGI(TAG, "boot: no creds (user forgot), waiting for UI");
    }
    s_has_creds = have_creds;

    wifi_config_t wc = {0};
    if (have_creds) {
        memset(wc.sta.ssid, 0, sizeof(wc.sta.ssid)); memcpy(wc.sta.ssid, ssid, strnlen(ssid, sizeof(wc.sta.ssid) - 1));
        memset(wc.sta.password, 0, sizeof(wc.sta.password)); memcpy(wc.sta.password, pass, strnlen(pass, sizeof(wc.sta.password) - 1));
        wc.sta.threshold.authmode = WIFI_AUTH_WPA2_PSK;
    }

    ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_STA));
    ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &wc));
    ESP_ERROR_CHECK(esp_wifi_start());
    esp_wifi_set_ps(WIFI_PS_NONE);
    ESP_LOGI(TAG, "WiFi Power Save disabled");
    ESP_ERROR_CHECK(esp_wifi_set_max_tx_power(44));

    if (!have_creds) {
        /* STA active, scan works, но connect не зовём и не блокируем app_main */
        return ESP_OK;
    }

    ESP_LOGI(TAG, "Connecting to SSID '%s'...", ssid);
    EventBits_t bits = xEventGroupWaitBits(s_events,
                          WIFI_CONNECTED_BIT | WIFI_FAIL_BIT,
                          pdFALSE, pdFALSE, portMAX_DELAY);
    if (bits & WIFI_CONNECTED_BIT) { ESP_LOGI(TAG, "Connected"); return ESP_OK; }
    ESP_LOGE(TAG, "Failed");
    return ESP_FAIL;
}

bool wifi_manager_is_connected(void) { return s_connected; }

int8_t wifi_manager_get_rssi(void)
{
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) == ESP_OK) {
        s_rssi = ap.rssi;
    }
    return s_rssi;
}

bool wifi_manager_has_credentials(void)
{
    bool ok = false;
    nvs_handle_t hn;
    if (nvs_open("wifi_cfg", NVS_READONLY, &hn) == ESP_OK) {
        uint8_t skip = 0;
        nvs_get_u8(hn, "boot_skip", &skip);
        if (skip == 0) {
            char s[33] = {0}; size_t l = sizeof(s);
            if (nvs_get_str(hn, "ssid", s, &l) == ESP_OK && s[0]) ok = true;
        }
        nvs_close(hn);
    }
    return ok;
}

/* ===== Scan / connection implementation (Pogoda_V1 additions) ===== */
esp_err_t wifi_manager_scan(wifi_scan_result_t *out, uint16_t max, uint16_t *count)
{
    if (!out || !count) return ESP_ERR_INVALID_ARG;
    *count = 0;

    /* Pause auto-reconnect while scanning; otherwise STA "connecting"
       makes esp_wifi_scan_start() return ESP_ERR_WIFI_STATE. */
    bool paused = false;
    s_scanning = true;
    if (!s_connected && s_has_creds) {
        ESP_LOGI("WM", "scan: pause auto-reconnect");
        esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(250));
        paused = true;
    }

    wifi_scan_config_t sc = { .show_hidden = false };
    esp_err_t err = ESP_FAIL;
    for (int _r = 0; _r < 6; _r++) {
        err = esp_wifi_scan_start(&sc, true);
        if (err == ESP_OK) break;
        if (err != ESP_ERR_WIFI_STATE) break;
        vTaskDelay(pdMS_TO_TICKS(300));
    }
    if (err != ESP_OK) {
        ESP_LOGW("WM", "scan_start: %s", esp_err_to_name(err));
        s_scanning = false;
        if (paused && !s_connected) { ESP_LOGI("WM", "scan: resume auto-reconnect"); esp_wifi_connect(); }
        return err;
    }
    uint16_t n = max;
    wifi_ap_record_t recs[WIFI_MAX_SCAN];
    err = esp_wifi_scan_get_ap_records(&n, recs);
    if (err != ESP_OK) {
        s_scanning = false;
        if (paused && !s_connected) { ESP_LOGI("WM", "scan: resume auto-reconnect"); esp_wifi_connect(); }
        return err;
    }
    for (uint16_t i = 0; i < n && i < max; i++) {
        strncpy(out[i].ssid, (const char *)recs[i].ssid, 32);
        out[i].ssid[32] = 0;
        out[i].rssi     = recs[i].rssi;
        out[i].secure   = (recs[i].authmode != WIFI_AUTH_OPEN);
    }
    *count = n;
    ESP_LOGI("WM", "scan: %u networks", n);
    s_scanning = false;
    if (paused && !s_connected) { ESP_LOGI("WM", "scan: resume auto-reconnect"); esp_wifi_connect(); }
    return ESP_OK;
}

const char *wifi_manager_get_connected_ssid(void)
{
    static char s_ssid[33] = {0};
    wifi_ap_record_t ap;
    if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) return NULL;
    strncpy(s_ssid, (const char *)ap.ssid, 32);
    s_ssid[32] = 0;
    return s_ssid;
}

typedef struct {
    char ssid[33];
    char pass[65];
} conn_args_t;

static StackType_t s_conn_stack[6144 / sizeof(StackType_t)];
static StaticTask_t s_conn_tcb;
static conn_args_t  s_conn_args;

static void connect_worker(void *arg)
{
    conn_args_t *a = (conn_args_t *)arg;
    s_has_creds = false; /* временно */
    s_retry     = 0;

    nvs_handle_t hn;
    if (nvs_open("wifi_cfg", NVS_READWRITE, &hn) == ESP_OK) {
        nvs_set_str(hn, "ssid", a->ssid);
        nvs_set_str(hn, "pass", a->pass);
        uint8_t skip = 0;
        nvs_set_u8(hn, "boot_skip", skip);
        nvs_commit(hn);
        nvs_close(hn);
    }

    wifi_config_t cfg = {0};
    memset(cfg.sta.ssid, 0, sizeof(cfg.sta.ssid)); memcpy(cfg.sta.ssid, a->ssid, strnlen(a->ssid, sizeof(cfg.sta.ssid) - 1));
    memset(cfg.sta.password, 0, sizeof(cfg.sta.password)); memcpy(cfg.sta.password, a->pass, strnlen(a->pass, sizeof(cfg.sta.password) - 1));
    cfg.sta.threshold.authmode = WIFI_AUTH_OPEN;

    esp_wifi_disconnect();
        vTaskDelay(pdMS_TO_TICKS(200)); /* Ждем, пока драйвер успокоится */
        esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &cfg);
        s_has_creds = true; /* Включаем авто-реконнект обратно */
        if (err == ESP_OK) err = esp_wifi_connect();
    ESP_LOGI("WM", "connect_worker: ssid='%s' err=%s", a->ssid, esp_err_to_name(err));

    vTaskDelete(NULL);
}

esp_err_t wifi_manager_connect(const char *ssid, const char *password)
{
    if (!ssid) return ESP_ERR_INVALID_ARG;
    s_user_connecting = true;
    strncpy(s_conn_args.ssid, ssid, sizeof(s_conn_args.ssid) - 1);
    s_conn_args.ssid[32] = 0;
    if (password) {
        strncpy(s_conn_args.pass, password, sizeof(s_conn_args.pass) - 1);
        s_conn_args.pass[64] = 0;
    } else {
        s_conn_args.pass[0] = 0;
    }
    TaskHandle_t h = xTaskCreateStatic(connect_worker, "conn_worker",
        sizeof(s_conn_stack) / sizeof(StackType_t), &s_conn_args, 5,
        s_conn_stack, &s_conn_tcb);
    return (h != NULL) ? ESP_OK : ESP_FAIL;
}

static StackType_t s_forget_stack[6144 / sizeof(StackType_t)];
static StaticTask_t s_forget_tcb;

static void forget_worker(void *arg)
{
    (void)arg;
    /* Гасим флаги ДО disconnect, чтобы wifi_evt не начал retry */
    s_has_creds = false;
    s_retry     = 0;
    s_connected = false;

    nvs_handle_t hn;
    if (nvs_open("nvs.net80211", NVS_READWRITE, &hn) == ESP_OK) {
        nvs_erase_key(hn, "sta.ssid");
        nvs_erase_key(hn, "sta.pswd");
        nvs_commit(hn);
        nvs_close(hn);
    }
    if (nvs_open("wifi_cfg", NVS_READWRITE, &hn) == ESP_OK) {
        nvs_erase_key(hn, "ssid");
        nvs_erase_key(hn, "pass");
        uint8_t skip = 1;
        nvs_set_u8(hn, "boot_skip", skip);
        nvs_commit(hn);
        nvs_close(hn);
    }

    /* Verify: после erase ssid должен исчезнуть */
    {
        char chk[33] = {0}; size_t cl = sizeof(chk);
        esp_err_t ce = ESP_ERR_INVALID_STATE;
        if (nvs_open("wifi_cfg", NVS_READONLY, &hn) == ESP_OK) {
            ce = nvs_get_str(hn, "ssid", chk, &cl);
            nvs_close(hn);
        }
        ESP_LOGI("WM", "forget: verify ssid get=%s", esp_err_to_name(ce));
    }

    esp_wifi_set_storage(WIFI_STORAGE_RAM);
    wifi_config_t empty = {0};
    esp_err_t err = esp_wifi_set_config(WIFI_IF_STA, &empty);
    if (err != ESP_OK) ESP_LOGW("WM", "set_config(empty): %s", esp_err_to_name(err));
    esp_wifi_disconnect();
    /* ждём, пока STA реально выйдет из connecting (до 1с) */
    for (int i = 0; i < 20; i++) {
        wifi_ap_record_t ap;
        if (esp_wifi_sta_get_ap_info(&ap) != ESP_OK) break;
        vTaskDelay(pdMS_TO_TICKS(50));
    }
    esp_wifi_set_storage(WIFI_STORAGE_FLASH);

    ESP_LOGI("WM", "forget: done (STA)");
    vTaskDelete(NULL);
}

esp_err_t wifi_manager_forget(void)
{
    TaskHandle_t h = xTaskCreateStatic(forget_worker, "forget_worker",
        sizeof(s_forget_stack) / sizeof(StackType_t), NULL, 5,
        s_forget_stack, &s_forget_tcb);
    return (h != NULL) ? ESP_OK : ESP_FAIL;
}
