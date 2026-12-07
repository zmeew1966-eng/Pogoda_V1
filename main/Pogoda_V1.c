#include "city_list.h"
#include "ui_city_picker.h"
#include "ui.h"
#include "alert_client.h"
#include "city_list.h"
#include "ui_city_picker.h"
#include <stdio.h>
#include "freertos/FreeRTOS.h"
#include "freertos/semphr.h"

 SemaphoreHandle_t s_lvgl_mutex = NULL;

#include "cJSON.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"  /* PATCH_V18_CRT_BUNDLE */
#include "esp_wifi.h"

#include "esp_log.h"
#include "sensor_receiver.h"
#include "web_server.h"
#include "sensor_manager.h"
#include "nvs.h"  /* PATCH_V18_GEO_NVS_TOP */
/* --- GEO: auto-detect city by public IP (multi-provider chain: ipwho.is -> ipapi.co -> ipinfo.io -> ip-api.com) --- */ /* PATCH_V18_GEO_COMMENT */
/* forward decl: ui.h is included lower in this file (see geo_detect) */
void ui_set_coords(double lat, double lon, const char *owm_api_key);

static double s_geo_lat = 55.7522;
static double s_geo_lon = 37.6156;
static char   s_geo_city[64] = "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2\xD0\xB0"; /* PATCH_V18_DEFAULT_CITY: Moscow */
static volatile bool s_geo_done = false;
/* --- v19.2: manual city picker --- */
static volatile bool s_geo_manual = false;
static volatile bool s_owm_refresh_now = false;
static int           s_current_city_idx = -1;

/* PATCH_V22_CITY_NVS: persist manually selected city across reboots. */
#define CITY_NVS_NS "city"
#define CITY_NVS_KEY "sel"
typedef struct {
    int32_t idx;
    float   lat;
    float   lon;
    char    name[64];
    char    region[64];
} city_persist_t;

/* NVS write must run on DRAM stack (nvs_commit disables SPI flash cache). */
static void city_save_worker(void *arg)
{
    city_persist_t *p = (city_persist_t *)arg;
    nvs_handle_t h;
    if (nvs_open(CITY_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, CITY_NVS_KEY, p, sizeof(*p));
        nvs_commit(h);
        nvs_close(h);
    }
    free(p);
    vTaskDelete(NULL);
}

static void city_save_async(const city_persist_t *p)
{
    city_persist_t *cp = (city_persist_t *)malloc(sizeof(*cp));
    if (!cp) return;
    *cp = *p;
    xTaskCreate(city_save_worker, "city_nvs", 3072, cp, 3, NULL);
}

static bool city_load(city_persist_t *out)
{
    nvs_handle_t h;
    size_t sz = sizeof(*out);
    bool ok = false;
    if (nvs_open(CITY_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        if (nvs_get_blob(h, CITY_NVS_KEY, out, &sz) == ESP_OK && sz == sizeof(*out)) ok = true;
        nvs_close(h);
    }
    return ok;
}
/* PATCH_V22_DEADLOCK_FIX: async UI update to avoid mutex deadlock */
typedef struct {
    char city[64];
    double lat;
    double lon;
} city_update_async_t;
static city_update_async_t s_async_update = {0};
static void city_update_async_cb(void * arg) {
    city_update_async_t *u = (city_update_async_t *)arg;
    ui_update_city(u->city);
    ui_set_coords(u->lat, u->lon, CONFIG_POGODA_OWM_API_KEY);
}
static void on_city_selected(int idx, const char *name_ru,
                             float lat, float lon,
                             const char *alert_region_ru)
{
    ESP_LOGI("CITY_PICK", "STEP 1: on_city_selected START (idx=%d)", idx);
    if (!name_ru) return;
    s_geo_lat = (double)lat;
    s_geo_lon = (double)lon;
        const char *display_name = city_get_display_name(idx);
    if (!display_name) display_name = name_ru; // fallback
    strncpy(s_geo_city, display_name, sizeof(s_geo_city) - 1);
    s_geo_city[sizeof(s_geo_city) - 1] = 0;
    s_geo_manual = true;
    s_geo_done = true;
    s_current_city_idx = idx;

    alert_client_set_region(alert_region_ru);
    ui_update_alert_icon_color(2); /* PATCH_L: default yellow */
    alert_client_request_refresh();

    /* PATCH_V22_DEADLOCK_FIX: use lv_async_call to avoid deadlock */
    strncpy(s_async_update.city, s_geo_city, sizeof(s_async_update.city) - 1);
    s_async_update.city[sizeof(s_async_update.city) - 1] = 0;
    s_async_update.lat = s_geo_lat;
    s_async_update.lon = s_geo_lon;
    ESP_LOGI("CITY_PICK", "STEP 2: Calling lv_async_call...");
    lv_async_call(city_update_async_cb, &s_async_update);
    ESP_LOGI("CITY_PICK", "STEP 3: on_city_selected END.");
    s_owm_refresh_now = true;
    {   /* PATCH_V22_CITY_NVS: save manual choice */
        city_persist_t cp = {0};
        cp.idx = idx;
        cp.lat = lat;
        cp.lon = lon;
        if (name_ru) strncpy(cp.name, name_ru, sizeof(cp.name) - 1);
        if (alert_region_ru) strncpy(cp.region, alert_region_ru, sizeof(cp.region) - 1);
        city_save_async(&cp);
    }    ESP_LOGI("GEO", "manual city: idx=%d %s (%.4f,%.4f) region=%s",
             idx, name_ru, lat, lon, alert_region_ru ? alert_region_ru : "?");
}

/* ---- card status dot automaton ---- */
#define WIFI_OFFLINE_LONG_US  (30LL * 1000000LL)  /* 30 s */

typedef struct {
    bool     wifi_ever_connected;
    bool     offline_long_fired;
    int64_t  boot_us;
    int64_t  lost_since_us;   /* 0 = WiFi up right now */
} net_state_t;

static net_state_t s_net = {0};


/* PATCH_V18_GEO_CHAIN: multi-provider geo fallback (ipwho.is -> ipapi.co -> ipinfo.io -> ip-api.com) */
static bool geo_parse_json(const char *json, double *lat, double *lon,
                         char *city, size_t city_size,
                         char *region, size_t region_size)  /* v19.0 */
{
    cJSON *r = cJSON_Parse(json);
    if (!r) return false;

    cJSON *suc  = cJSON_GetObjectItem(r, "success");
    if (cJSON_IsBool(suc) && !cJSON_IsTrue(suc)) { cJSON_Delete(r); return false; }
    cJSON *errj = cJSON_GetObjectItem(r, "error");
    if (cJSON_IsBool(errj) && cJSON_IsTrue(errj)) { cJSON_Delete(r); return false; }
    cJSON *st   = cJSON_GetObjectItem(r, "status");
    if (cJSON_IsString(st) && strcmp(st->valuestring, "success") != 0) {
        cJSON_Delete(r); return false;
    }

    bool have = false;
    double la = 0.0, lo = 0.0;

    cJSON *jla = cJSON_GetObjectItem(r, "latitude");
    cJSON *jlo = cJSON_GetObjectItem(r, "longitude");
    if (cJSON_IsNumber(jla) && cJSON_IsNumber(jlo)) {
        la = jla->valuedouble; lo = jlo->valuedouble; have = true;
    }
    if (!have) {
        jla = cJSON_GetObjectItem(r, "lat");
        jlo = cJSON_GetObjectItem(r, "lon");
        if (cJSON_IsNumber(jla) && cJSON_IsNumber(jlo)) {
            la = jla->valuedouble; lo = jlo->valuedouble; have = true;
        }
    }
    if (!have) {
        cJSON *jloc = cJSON_GetObjectItem(r, "loc");
        if (cJSON_IsString(jloc)) {
            char lbuf[64];
            strncpy(lbuf, jloc->valuestring, sizeof(lbuf) - 1);
            lbuf[sizeof(lbuf) - 1] = 0;
            char *comma = strchr(lbuf, ',');
            if (comma) {
                *comma = 0;
                la = atof(lbuf); lo = atof(comma + 1); have = true;
            }
        }
    }

    if (have) {
        /* v19.0: region (ipwho.is/ipapi.co/ipinfo.io = "region"; ip-api.com = "regionName") */
        if (region && region_size) {
            cJSON *jreg = cJSON_GetObjectItem(r, "region");
            if (!cJSON_IsString(jreg)) jreg = cJSON_GetObjectItem(r, "regionName");
            if (cJSON_IsString(jreg)) {
                strncpy(region, jreg->valuestring, region_size - 1);
                region[region_size - 1] = 0;
            }
        }
        cJSON *jcit = cJSON_GetObjectItem(r, "city");
        if (cJSON_IsString(jcit)) {
            strncpy(city, jcit->valuestring, city_size - 1);
            city[city_size - 1] = 0;
        }
        *lat = la; *lon = lo;
    }
    cJSON_Delete(r);
    return have;
}

typedef struct {
    const char *url;
    uint32_t    timeout_ms;
    bool        need_crt;
} geo_provider_t;

/* PATCH_V18_GEO_NVS_HELPERS: read/write last working provider index.
   Write goes through DRAM-stack task because geo_detect() runs in
   weather_task (PSRAM stack) and nvs_commit disables SPI flash cache. */
#define GEO_NVS_NS  "geo"
#define GEO_NVS_KEY "ok_idx"

/* PATCH_V18_GEO_NVS_READ_AT_BOOT: NVS read MUST run on DRAM stack.
   weather_task uses PSRAM stack; nvs_get_i8 disables SPI flash cache
   -> assert esp_task_stack_is_sane_cache_disabled. */
static int s_geo_ok_idx_cached = 0;

static int geo_load_ok_idx_raw(void) {
    nvs_handle_t h;
    int8_t v = 0;
    if (nvs_open(GEO_NVS_NS, NVS_READONLY, &h) == ESP_OK) {
        nvs_get_i8(h, GEO_NVS_KEY, &v);
        nvs_close(h);
    }
    return (int)v;
}

static int geo_load_ok_idx(void) {
    return s_geo_ok_idx_cached;
}

static void geo_save_worker(void *arg) {
    int idx = (int)(intptr_t)arg;
    nvs_handle_t h;
    if (nvs_open(GEO_NVS_NS, NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_i8(h, GEO_NVS_KEY, (int8_t)idx);
        nvs_commit(h);
        nvs_close(h);
    }
    vTaskDelete(NULL);
}

static void geo_save_ok_idx(int idx) {
    xTaskCreate(geo_save_worker, "geo_nvs", 3072, (void*)(intptr_t)idx, 3, NULL);
}
static const geo_provider_t s_geo_providers[] = {
    { "https://ipwho.is/",                                          8000, true  },
    { "https://ipapi.co/json/",                                     8000, true  },
    { "https://ipinfo.io/json",                                     8000, true  },
    { "http://ip-api.com/json/?fields=status,city,lat,lon,regionName", 5000, false },
};

/* v19.0: English region name -> Russian substring for alert areaDesc matching.
   Moscow/Moscow Oblast -> "Р СљР С•РЎРѓР С”Р Р†" (prefix of Р СљР С•РЎРѓР С”Р Р†Р В° + Р СљР С•РЎРѓР С”Р С•Р Р†РЎРѓР С”Р В°РЎРЏ). */
static const char *en_region_to_ru(const char *en) {
    if (!en || !en[0]) return "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2";
    char low[64]; size_t n = strlen(en); if (n >= sizeof(low)) n = sizeof(low) - 1;
    for (size_t i = 0; i < n; i++) { char c = en[i]; low[i] = (c >= 'A' && c <= 'Z') ? (c + 32) : c; }
    low[n] = 0;
    if (strstr(low, "moscow") || strstr(low, "moskva"))            return "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2";
    if (strstr(low, "leningrad") || strstr(low, "petersburg"))     return "\xD0\x9B\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xBD\xD0\xB3\xD1\x80\xD0\xB0\xD0\xB4";
    if (strstr(low, "novosibirsk"))      return "\xD0\x9D\xD0\xBE\xD0\xB2\xD0\xBE\xD1\x81\xD0\xB8\xD0\xB1\xD0\xB8\xD1\x80\xD1\x81\xD0\xBA";
    if (strstr(low, "sverdlovsk") || strstr(low, "yekaterinburg")) return "\xD0\xA1\xD0\xB2\xD0\xB5\xD1\x80\xD0\xB4\xD0\xBB\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "tatarstan") || strstr(low, "kazan"))         return "\xD0\xA2\xD0\xB0\xD1\x82\xD0\xB0\xD1\x80\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD";
    if (strstr(low, "krasnodar"))        return "\xD0\x9A\xD1\x80\xD0\xB0\xD1\x81\xD0\xBD\xD0\xBE\xD0\xB4\xD0\xB0\xD1\x80";
    if (strstr(low, "rostov"))           return "\xD0\xA0\xD0\xBE\xD1\x81\xD1\x82\xD0\xBE\xD0\xB2";
    if (strstr(low, "chelyabinsk"))      return "\xD0\xA7\xD0\xB5\xD0\xBB\xD1\x8F\xD0\xB1\xD0\xB8\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "nizhny") || strstr(low, "nijniy"))           return "\xD0\x9D\xD0\xB8\xD0\xB6\xD0\xB5\xD0\xB3\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB4\xD1\x81\xD0\xBA";
    if (strstr(low, "samara"))           return "\xD0\xA1\xD0\xB0\xD0\xBC\xD0\xB0\xD1\x80";
    if (strstr(low, "bashkortostan") || strstr(low, "ufa"))       return "\xD0\x91\xD0\xB0\xD1\x88\xD0\xBA\xD0\xBE\xD1\x80\xD1\x82\xD0\xBE\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD";
    if (strstr(low, "krasnoyarsk"))      return "\xD0\x9A\xD1\x80\xD0\xB0\xD1\x81\xD0\xBD\xD0\xBE\xD1\x8F\xD1\x80\xD1\x81\xD0\xBA";
    if (strstr(low, "perm"))             return "\xD0\x9F\xD0\xB5\xD1\x80\xD0\xBC";
    if (strstr(low, "voronezh"))         return "\xD0\x92\xD0\xBE\xD1\x80\xD0\xBE\xD0\xBD\xD0\xB5\xD0\xB6\xD1\x81\xD0\xBA";
    if (strstr(low, "volgograd"))        return "\xD0\x92\xD0\xBE\xD0\xBB\xD0\xB3\xD0\xBE\xD0\xB3\xD1\x80\xD0\xB0\xD0\xB4";
    if (strstr(low, "saratov"))          return "\xD0\xA1\xD0\xB0\xD1\x80\xD0\xB0\xD1\x82\xD0\xBE\xD0\xB2";
    if (strstr(low, "tyumen"))           return "\xD0\xA2\xD1\x8E\xD0\xBC\xD0\xB5\xD0\xBD";
    if (strstr(low, "irkutsk"))          return "\xD0\x98\xD1\x80\xD0\xBA\xD1\x83\xD1\x82\xD1\x81\xD0\xBA";
    if (strstr(low, "primorsky") || strstr(low, "vladivostok"))   return "\xD0\x9F\xD1\x80\xD0\xB8\xD0\xBC\xD0\xBE\xD1\x80\xD1\x81\xD0\xBA";
    if (strstr(low, "khabarovsk"))       return "\xD0\xA5\xD0\xB0\xD0\xB1\xD0\xB0\xD1\x80\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "kaliningrad"))      return "\xD0\x9A\xD0\xB0\xD0\xBB\xD0\xB8\xD0\xBD\xD0\xB8\xD0\xBD\xD0\xB3\xD1\x80\xD0\xB0\xD0\xB4";
    if (strstr(low, "murmansk"))         return "\xD0\x9C\xD1\x83\xD1\x80\xD0\xBC\xD0\xB0\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "arkhangelsk"))      return "\xD0\x90\xD1\x80\xD1\x85\xD0\xB0\xD0\xBD\xD0\xB3\xD0\xB5\xD0\xBB\xD1\x8C\xD1\x81\xD0\xBA";
    if (strstr(low, "belgorod"))         return "\xD0\x91\xD0\xB5\xD0\xBB\xD0\xB3\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB4";
    if (strstr(low, "bryansk"))          return "\xD0\x91\xD1\x80\xD1\x8F\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "vladimir"))         return "\xD0\x92\xD0\xBB\xD0\xB0\xD0\xB4\xD0\xB8\xD0\xBC\xD0\xB8\xD1\x80";
    if (strstr(low, "kaluga"))           return "\xD0\x9A\xD0\xB0\xD0\xBB\xD1\x83\xD0\xB6\xD1\x81\xD0\xBA";
    if (strstr(low, "tula"))             return "\xD0\xA2\xD1\x83\xD0\xBB\xD1\x8C\xD1\x81\xD0\xBA";
    if (strstr(low, "ryazan"))           return "\xD0\xA0\xD1\x8F\xD0\xB7\xD0\xB0\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "tver"))             return "\xD0\xA2\xD0\xB2\xD0\xB5\xD1\x80\xD1\x81\xD0\xBA";
    if (strstr(low, "yaroslavl"))        return "\xD0\xAF\xD1\x80\xD0\xBE\xD1\x81\xD0\xBB\xD0\xB0\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "smolensk"))         return "\xD0\xA1\xD0\xBC\xD0\xBE\xD0\xBB\xD0\xB5\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "oryol") || strstr(low, "orel"))              return "\xD0\x9E\xD1\x80\xD0\xBB\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "kursk"))            return "\xD0\x9A\xD1\x83\xD1\x80\xD1\x81\xD0\xBA";
    if (strstr(low, "lipetsk"))          return "\xD0\x9B\xD0\xB8\xD0\xBF\xD0\xB5\xD1\x86\xD0\xBA";
    if (strstr(low, "tambov"))           return "\xD0\xA2\xD0\xB0\xD0\xBC\xD0\xB1\xD0\xBE\xD0\xB2";
    if (strstr(low, "penza"))            return "\xD0\x9F\xD0\xB5\xD0\xBD\xD0\xB7\xD0\xB5\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "ulyanovsk"))        return "\xD0\xA3\xD0\xBB\xD1\x8C\xD1\x8F\xD0\xBD\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "orenburg"))         return "\xD0\x9E\xD1\x80\xD0\xB5\xD0\xBD\xD0\xB1\xD1\x83\xD1\x80\xD0\xB3";
    if (strstr(low, "astrakhan"))        return "\xD0\x90\xD1\x81\xD1\x82\xD1\x80\xD0\xB0\xD1\x85\xD0\xB0\xD0\xBD\xD1\x81\xD0\xBA";
    if (strstr(low, "dagestan"))         return "\xD0\x94\xD0\xB0\xD0\xB3\xD0\xB5\xD1\x81\xD1\x82\xD0\xB0\xD0\xBD";
    if (strstr(low, "chechnya") || strstr(low, "chechen"))        return "\xD0\xA7\xD0\xB5\xD1\x87\xD0\xB5\xD0\xBD";
    if (strstr(low, "ingushetia"))       return "\xD0\x98\xD0\xBD\xD0\xB3\xD1\x83\xD1\x88\xD0\xB5\xD1\x82";
    if (strstr(low, "ossetia") || strstr(low, "alania"))          return "\xD0\x9E\xD1\x81\xD0\xB5\xD1\x82\xD0\xB8\xD1\x8F";
    if (strstr(low, "kabardino"))        return "\xD0\x9A\xD0\xB0\xD0\xB1\xD0\xB0\xD1\x80\xD0\xB4\xD0\xB8\xD0\xBD\xD0\xBE";
    if (strstr(low, "karachay"))         return "\xD0\x9A\xD0\xB0\xD1\x80\xD0\xB0\xD1\x87\xD0\xB0\xD0\xB5\xD0\xB2\xD0\xBE";
    if (strstr(low, "adygea"))           return "\xD0\x90\xD0\xB4\xD1\x8B\xD0\xB3\xD0\xB5\xD1\x8F";
    if (strstr(low, "kalmykia"))         return "\xD0\x9A\xD0\xB0\xD0\xBB\xD0\xBC\xD1\x8B\xD0\xBA";
    if (strstr(low, "karelia"))          return "\xD0\x9A\xD0\xB0\xD1\x80\xD0\xB5\xD0\xBB";
    if (strstr(low, "komi"))             return "\xD0\x9A\xD0\xBE\xD0\xBC\xD0\xB8";
    if (strstr(low, "mordovia"))         return "\xD0\x9C\xD0\xBE\xD1\x80\xD0\xB4\xD0\xBE\xD0\xB2\xD0\xB8";
    if (strstr(low, "chuvashia"))        return "\xD0\xA7\xD1\x83\xD0\xB2\xD0\xB0\xD1\x88";
    if (strstr(low, "mari el") || strstr(low, "mariy"))           return "\xD0\x9C\xD0\xB0\xD1\x80\xD0\xB8";
    if (strstr(low, "udmurtia") || strstr(low, "izhevsk"))        return "\xD0\xA3\xD0\xB4\xD0\xBC\xD1\x83\xD1\x80\xD1\x82";
    if (strstr(low, "kirov"))            return "\xD0\x9A\xD0\xB8\xD1\x80\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "pskov"))            return "\xD0\x9F\xD1\x81\xD0\xBA\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "novgorod"))         return "\xD0\x9D\xD0\xBE\xD0\xB2\xD0\xB3\xD0\xBE\xD1\x80\xD0\xBE\xD0\xB4\xD1\x81\xD0\xBA";
    if (strstr(low, "vologda"))          return "\xD0\x92\xD0\xBE\xD0\xBB\xD0\xBE\xD0\xB3\xD0\xBE\xD0\xB4\xD1\x81\xD0\xBA";
    if (strstr(low, "kostroma"))         return "\xD0\x9A\xD0\xBE\xD1\x81\xD1\x82\xD1\x80\xD0\xBE\xD0\xBC\xD1\x81\xD0\xBA";
    if (strstr(low, "ivanovo"))          return "\xD0\x98\xD0\xB2\xD0\xB0\xD0\xBD\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "kemerovo") || strstr(low, "kuzbass"))        return "\xD0\x9A\xD0\xB5\xD0\xBC\xD0\xB5\xD1\x80\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA";
    if (strstr(low, "tomsk"))            return "\xD0\xA2\xD0\xBE\xD0\xBC\xD1\x81\xD0\xBA";
    if (strstr(low, "omsk"))             return "\xD0\x9E\xD0\xBC\xD1\x81\xD0\xBA";
    if (strstr(low, "altai"))            return "\xD0\x90\xD0\xBB\xD1\x82\xD0\xB0\xD0\xB9";
    if (strstr(low, "sakhalin"))         return "\xD0\xA1\xD0\xB0\xD1\x85\xD0\xB0\xD0\xBB\xD0\xB8\xD0\xBD";
    if (strstr(low, "amur"))             return "\xD0\x90\xD0\xBC\xD1\x83\xD1\x80\xD1\x81\xD0\xBA";
    if (strstr(low, "magadan"))          return "\xD0\x9C\xD0\xB0\xD0\xB3\xD0\xB0\xD0\xB4\xD0\xB0\xD0\xBD";
    if (strstr(low, "kamchatka"))        return "\xD0\x9A\xD0\xB0\xD0\xBC\xD1\x87\xD0\xB0\xD1\x82\xD0\xBA";
    if (strstr(low, "sakha") || strstr(low, "yakutia"))           return "\xD0\xA1\xD0\xB0\xD1\x85\xD0\xB0";
    if (strstr(low, "buryatia"))         return "\xD0\x91\xD1\x83\xD1\x80\xD1\x8F\xD1\x82";
    if (strstr(low, "zabaykalsky") || strstr(low, "chita"))       return "\xD0\x97\xD0\xB0\xD0\xB1\xD0\xB0\xD0\xB9\xD0\xBA\xD0\xB0\xD0\xBB\xD1\x8C\xD1\x81\xD0\xBA";
    if (strstr(low, "tuva"))             return "\xD0\xA2\xD1\x8B\xD0\xB2\xD0\xB0";
    if (strstr(low, "khakassia"))        return "\xD0\xA5\xD0\xB0\xD0\xBA\xD0\xB0\xD1\x81";
    if (strstr(low, "chukotka"))         return "\xD0\xA7\xD1\x83\xD0\xBA\xD0\xBE\xD1\x82\xD1\x81\xD0\xBA";
    if (strstr(low, "jewish"))           return "\xD0\x95\xD0\xB2\xD1\x80\xD0\xB5\xD0\xB9\xD1\x81\xD0\xBA";
    if (strstr(low, "nenets"))           return "\xD0\x9D\xD0\xB5\xD0\xBD\xD0\xB5\xD1\x86";
    if (strstr(low, "yamalo") || strstr(low, "yamal"))            return "\xD0\xAF\xD0\xBC\xD0\xB0\xD0\xBB\xD0\xBE-\xD0\x9D\xD0\xB5\xD0\xBD\xD0\xB5\xD1\x86";
    if (strstr(low, "khanty") || strstr(low, "mansi"))            return "\xD0\xA5\xD0\xB0\xD0\xBD\xD1\x82\xD1\x8B-\xD0\x9C\xD0\xB0\xD0\xBD\xD1\x81\xD0\xB8\xD0\xB9\xD1\x81\xD0\xBA";
    if (strstr(low, "kurgan"))           return "\xD0\x9A\xD1\x83\xD1\x80\xD0\xB3\xD0\xB0\xD0\xBD";
    return "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2";
}
static esp_err_t geo_detect(void)
{
    const int n_prov = (int)(sizeof(s_geo_providers) / sizeof(s_geo_providers[0]));
    int start = geo_load_ok_idx();
    if (start < 0 || start >= n_prov) start = 0;
    if (start != 0) ESP_LOGI("GEO", "starting from cached provider #%d", start);
    for (int k = 0; k < n_prov; k++) {
        int i = (start + k) % n_prov;
        const geo_provider_t *p = &s_geo_providers[i];
        ESP_LOGI("GEO", "try #%d (attempt %d/%d): %s", i, k + 1, n_prov, p->url);

        esp_http_client_config_t cfg = {
            .url               = p->url,
            .timeout_ms        = p->timeout_ms,
            .crt_bundle_attach = p->need_crt ? esp_crt_bundle_attach : NULL,
        };
        esp_http_client_handle_t c = esp_http_client_init(&cfg);
        if (!c) { ESP_LOGW("GEO", "  #%d init failed", i); continue; }

        esp_err_t err = esp_http_client_open(c, 0);
        if (err != ESP_OK) {
            ESP_LOGW("GEO", "  #%d open failed: %s", i, esp_err_to_name(err));
            esp_http_client_cleanup(c);
            continue;
        }
        int64_t clen = esp_http_client_fetch_headers(c);
        int status = esp_http_client_get_status_code(c);
        if (clen < 0 || status != 200) {
            ESP_LOGW("GEO", "  #%d HTTP %d clen=%lld", i, status, (long long)clen);
            esp_http_client_close(c);
            esp_http_client_cleanup(c);
            continue;
        }

        char buf[1024] = {0};
        int n = esp_http_client_read(c, buf, sizeof(buf) - 1);
        esp_http_client_close(c);
        esp_http_client_cleanup(c);
        if (n <= 0) { ESP_LOGW("GEO", "  #%d empty body", i); continue; }

        double lat = 0.0, lon = 0.0;
        char city[64] = {0};
          char region[64] = {0};   /* v19.0 */
        if (!geo_parse_json(buf, &lat, &lon, city, sizeof(city), region, sizeof(region))) {
            ESP_LOGW("GEO", "  #%d parse failed", i);
            continue;
        }
        if (lat == 0.0 && lon == 0.0) {
            ESP_LOGW("GEO", "  #%d zero coords", i);
            continue;
        }

        s_geo_lat = lat;
        s_geo_lon = lon;
        if (city[0]) {
            strncpy(s_geo_city, city, sizeof(s_geo_city) - 1);
            s_geo_city[sizeof(s_geo_city) - 1] = 0;
        }
        /* v19.0: set alert region */
          const char *region_ru = en_region_to_ru(region);
          alert_client_set_region(region_ru);
          ESP_LOGI("GEO", "GEO OK #%d: city='%s' region='%s'->ru='%s' lat=%.4f lon=%.4f",
                   i, s_geo_city, region, region_ru, s_geo_lat, s_geo_lon);
        ui_set_coords(s_geo_lat, s_geo_lon, CONFIG_POGODA_OWM_API_KEY);
        /* PATCH_V18_GEO_CACHE: remember provider for next boot */
        if (i != start) {
            ESP_LOGI("GEO", "cached provider updated: %d -> %d", start, i);
            geo_save_ok_idx(i);
        }
        s_geo_done = true;
        {
            int ci = city_find_by_name(s_geo_city);
            if (ci >= 0) {
                s_current_city_idx = ci;
                ui_city_picker_set_current(ci);
            }
        }
        return ESP_OK;
    }
    ESP_LOGE("GEO", "all providers failed, keep fallback Moscow");
    return ESP_FAIL;
}
/* ------------------------------------------------------- */
#include "freertos/task.h"
#include "freertos/idf_additions.h"
#include "esp_log.h"
#include "sensor_receiver.h"
#include "web_server.h"
#include "sensor_manager.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "nvs_flash.h"
#include "nvs.h"  /* PATCH_V18_GEO_CACHE_INC */
#include "mdns.h"
#include "space_weather.h"
#include "lvgl.h"
#include "display.h"
#include "touch.h"
#include "wifi_manager.h"
#include "owm_client.h"

#include "esp_sntp.h"
#include <time.h>
#include <stdlib.h>


static const char *TAG = "MAIN";

static void log_heap(const char *where)
{
    ESP_LOGI(TAG, "HEAP %-24s internal=%6u  PSRAM=%7u",
             where,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
}

static bool check_heap(const char *where)
{
    bool ok = heap_caps_check_integrity_all(true);
    ESP_LOGI(TAG, "INTEGRITY %-19s %s", where, ok ? "OK" : "*** FAIL ***");
    return ok;
}

static void lv_tick_cb(void *arg) { (void)arg; lv_tick_inc(2); }

static void lvgl_handler_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "lvgl_handler_task started");
    uint32_t counter = 0;
    while (1) {
        if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) { lv_timer_handler(); xSemaphoreGive(s_lvgl_mutex); }
        counter++;
        if (counter <= 5) {
            ESP_LOGI(TAG, "lv_timer_handler #%u", (unsigned)counter);
        } else if ((counter % 100) == 0) {
            UBaseType_t hwm = uxTaskGetStackHighWaterMark(NULL);
            ESP_LOGI(TAG, "lv_timer_handler #%u  stack_hwm=%u words (~%u bytes free)",
                     (unsigned)counter, (unsigned)hwm, (unsigned)(hwm * 4));
        }
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

static void weather_task(void *arg)
{
    (void)arg;
    ESP_LOGI(TAG, "weather_task started");
    vTaskDelay(pdMS_TO_TICKS(1500));
    owm_weather_t w;
    bool    last_conn = false;
    int64_t last_fetch_us = 0;
    while (1) {
        bool    conn = wifi_manager_is_connected();
        int64_t now_us = esp_timer_get_time();
        bool    just_conn = conn && !last_conn;
        bool    stale = conn && (last_fetch_us == 0 || (now_us - last_fetch_us) >= 600LL * 1000000LL);
        if (conn && (just_conn || stale || s_owm_refresh_now)) {
            if (!s_geo_done && !s_geo_manual) {
                if (geo_detect() == ESP_OK) {
                    /* PATCH_V20_ALERT_REFRESH: new region detected -> poll alerts now,
                       don't wait for the 20-minute timer. */
                    alert_client_request_refresh();
                }
            }
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                ui_update_wifi_state(true, wifi_manager_get_rssi());
                if (s_geo_done) ui_update_city(s_geo_city);
                xSemaphoreGive(s_lvgl_mutex);
            }
            esp_err_t err = owm_client_fetch_by_coord(CONFIG_POGODA_OWM_API_KEY,
                                                      s_geo_lat, s_geo_lon,
                                                      CONFIG_POGODA_OWM_LANG, &w);
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                if (err == ESP_OK) {
                    ui_update_weather(&w);
                    ui_set_dot_state_card(UI_CARD_HUM,   UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_PRESS, UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_WIND,  UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_UV,    UI_DOT_OK);
                    ui_set_dot_state_card(UI_CARD_AQI,   UI_DOT_OK);
                } else {
                    ESP_LOGW(TAG, "OWM fetch failed: %s", esp_err_to_name(err));
                    ui_set_dot_state_card(UI_CARD_HUM,   UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_PRESS, UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_WIND,  UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_UV,    UI_DOT_FETCH_FAIL);
                    ui_set_dot_state_card(UI_CARD_AQI,   UI_DOT_FETCH_FAIL);
                }
                xSemaphoreGive(s_lvgl_mutex);
            }
            last_fetch_us = now_us;
            s_owm_refresh_now = false;
        }

        /* Space weather (Kp index) Р С—РЎвЂ”Р вЂ¦ refresh every hour, independent of OWM */
        static int64_t last_space_us = 0;
        bool space_stale = conn && (last_space_us == 0 ||
                                    (now_us - last_space_us) >= 3600LL * 1000000LL);
        if (space_stale) {
            space_weather_t sw;
            esp_err_t sw_err = space_weather_fetch(&sw);
        if (sw_err == ESP_OK) {
            esp_err_t f_err = space_weather_fetch_forecast();
            (void)space_weather_fetch_month();
            if (f_err != ESP_OK) {
                ESP_LOGW(TAG, "forecast fetch: %d", f_err);
            }
        }
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                if (sw_err == ESP_OK) {
                    ui_update_kp(&sw);
                    ui_set_dot_state_card(UI_CARD_KP, UI_DOT_OK);
                } else {
                    ui_set_dot_state_card(UI_CARD_KP, UI_DOT_FETCH_FAIL);
                }
                xSemaphoreGive(s_lvgl_mutex);
            }
            if (sw_err == ESP_OK) {
                last_space_us = now_us;
                ESP_LOGI(TAG, "Space weather updated: Kp=%d", sw.kp);
            } else {
                ESP_LOGW(TAG, "Space weather fetch failed: %s", esp_err_to_name(sw_err));
            }
        }
        last_conn = conn;
        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}


/* ---------- SNTP + clock UI tick ---------- */
static void init_sntp(void)
{
    setenv("TZ", "MSK-3", 1);
    tzset();
    esp_sntp_setoperatingmode(ESP_SNTP_OPMODE_POLL);
    esp_sntp_setservername(0, "pool.ntp.org");
    esp_sntp_setservername(1, "time.google.com");
    esp_sntp_setservername(2, "time.cloudflare.com");
    esp_sntp_init();
    ESP_LOGI(TAG, "SNTP: init, pool.ntp.org, TZ=MSK-3");
}

extern void ui_update_time(const char *hhmm);
extern void ui_update_date(const char *d_mmm);

static void clock_async_cb(void *unused)
{
    (void)unused;
    time_t now = time(NULL);
    struct tm ti;
    localtime_r(&now, &ti);
    if (ti.tm_year < 100) return;
    char tb[8];
    snprintf(tb, sizeof(tb), "%02d:%02d", ti.tm_hour, ti.tm_min);
    static const char *mon[] = {
        "\xD1\x8F\xD0\xBD\xD0\xB2",
        "\xD1\x84\xD0\xB5\xD0\xB2",
        "\xD0\xBC\xD0\xB0\xD1\x80",
        "\xD0\xB0\xD0\xBF\xD1\x80",
        "\xD0\xBC\xD0\xB0\xD1\x8F",
        "\xD0\xB8\xD1\x8E\xD0\xBD",
        "\xD0\xB8\xD1\x8E\xD0\xBB",
        "\xD0\xB0\xD0\xB2\xD0\xB3",
        "\xD1\x81\xD0\xB5\xD0\xBD",
        "\xD0\xBE\xD0\xBA\xD1\x82",
        "\xD0\xBD\xD0\xBE\xD1\x8F",
        "\xD0\xB4\xD0\xB5\xD0\xBA"
    };
    char db[24];
    if (ti.tm_mon >= 0 && ti.tm_mon < 12) {
        snprintf(db, sizeof(db), "%d %s", ti.tm_mday, mon[ti.tm_mon]);
        ui_update_date(db);
    }
    ui_update_time(tb);
}

static void clock_task(void *arg)
{
    (void)arg;
    bool sntp_done = false;
    while (1) {
        if (!sntp_done) {
            time_t now = time(NULL);
            if (now >= 1700000000) {
                sntp_done = true;
                ESP_LOGI(TAG, "SNTP: time synced");
            }
        }

        bool _wc = wifi_manager_is_connected();
        int8_t _wr = _wc ? wifi_manager_get_rssi() : 0;

        {
            static int _s_down = 0;
            if (_wc || !wifi_manager_has_credentials()) { _s_down = 0; } else {
                if (++_s_down >= 10) {
                    ESP_LOGW("CLOCK", "WiFi watchdog: forcing esp_wifi_connect()");
                    esp_wifi_connect();
                    _s_down = 0;
                }
            }
        }

        if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
            if (sntp_done) {
                lv_result_t res = lv_async_call(clock_async_cb, NULL);
                if (res != LV_RESULT_OK) {
                    ESP_LOGW(TAG, "clock_task: lv_async_call failed");
                }
            }
            ui_update_wifi_state(_wc, _wr);
            ui_update_city(s_geo_city);

            /* --- dot-state automaton --- */
            int64_t now_us = esp_timer_get_time();
            if (_wc) {
                s_net.wifi_ever_connected = true;
                s_net.lost_since_us       = 0;
                s_net.offline_long_fired  = false;
                /* OK/FAIL per card is set by weather_task right after fetch */
            } else {
                if (s_net.lost_since_us == 0) {
                    s_net.lost_since_us = now_us;
                }
                int64_t down_us = now_us - s_net.lost_since_us;
                bool boot_phase = (!s_net.wifi_ever_connected) &&
                                  (now_us - s_net.boot_us < WIFI_OFFLINE_LONG_US);
                if (!boot_phase && down_us >= WIFI_OFFLINE_LONG_US &&
                    !s_net.offline_long_fired) {
                    s_net.offline_long_fired = true;
                    ui_set_dot_state_all(UI_DOT_OFFLINE);
                }
                /* 1..29 s without WiFi: keep last known color, no change */
            }
            xSemaphoreGive(s_lvgl_mutex);
        }

        vTaskDelay(pdMS_TO_TICKS(1000));
    }
}
void app_main(void)
{
    esp_log_level_set("esp_http_client", ESP_LOG_DEBUG);
    esp_log_level_set("HTTP_CLIENT", ESP_LOG_DEBUG);
    esp_log_level_set("esp-tls", ESP_LOG_DEBUG);
    esp_log_level_set("esp_tls", ESP_LOG_DEBUG);
    ESP_LOGI(TAG, "=== Pogoda_V1 starting ===");
    s_net.boot_us = esp_timer_get_time();
    s_net.wifi_ever_connected = false;
    s_net.offline_long_fired   = false;
    s_net.lost_since_us        = 0;
    s_lvgl_mutex = xSemaphoreCreateMutex();
    check_heap("boot");
    log_heap("boot");

    /* Small delay so all system tasks settle */
    vTaskDelay(pdMS_TO_TICKS(200));

    esp_err_t nvs_err = nvs_flash_init();
    if (nvs_err == ESP_ERR_NVS_NO_FREE_PAGES ||
        nvs_err == ESP_ERR_NVS_NEW_VERSION_FOUND) {
        ESP_ERROR_CHECK(nvs_flash_erase());
        nvs_err = nvs_flash_init();
    }
    ESP_ERROR_CHECK(nvs_err);
    sensor_manager_init();
    /* PATCH_V18_GEO_NVS_READ_AT_BOOT: read on main_task DRAM stack */
    s_geo_ok_idx_cached = geo_load_ok_idx_raw();
    ESP_LOGI(TAG, "GEO: cached ok_idx from NVS = %d", s_geo_ok_idx_cached);
    check_heap("after nvs");
    log_heap("after nvs");

    lv_init();
    check_heap("after lv_init");
    log_heap("after lv_init");

    ESP_ERROR_CHECK(display_init());
    check_heap("after display_init");
    log_heap("after display_init");

    ESP_ERROR_CHECK(touch_init());
    check_heap("after touch_init");
    log_heap("after touch_init");

    ui_init();
    check_heap("after ui_init");
    log_heap("after ui_init");
    /* PATCH_V20_ALERT_INIT_EARLY: init alert module BEFORE weather_task.
       weather_task -> geo_detect() -> alert_client_set_region() silently
       drops the region when s_mtx == NULL, which happens if this runs late. */
    ui_city_picker_set_callback(on_city_selected);
    alert_client_init();
    {   /* PATCH_V22_CITY_NVS: restore saved manual city on boot */
        city_persist_t cp;
        if (false && city_load(&cp)) /* PATCH_I_BOOT_IP_ALWAYS: geo_detect by IP on every power-on */ {
            s_geo_lat = (double)cp.lat;
            s_geo_lon = (double)cp.lon;
            strncpy(s_geo_city, cp.name, sizeof(s_geo_city) - 1);
            s_geo_city[sizeof(s_geo_city) - 1] = 0;
            s_geo_manual = true;
            s_geo_done = true;
            s_current_city_idx = cp.idx;
            if (cp.region[0]) {
                alert_client_set_region(cp.region);
                alert_client_request_refresh();
            }
            ui_set_coords(s_geo_lat, s_geo_lon, CONFIG_POGODA_OWM_API_KEY);
            if (s_lvgl_mutex && xSemaphoreTake(s_lvgl_mutex, portMAX_DELAY) == pdTRUE) {
                ui_update_city(s_geo_city);
                xSemaphoreGive(s_lvgl_mutex);
            }
            ESP_LOGI(TAG, "city restored from NVS: idx=%d %s (%.4f,%.4f) region=%s",
                     cp.idx, cp.name, cp.lat, cp.lon, cp.region);
        }
    }
    ESP_LOGI(TAG, "alert_client_init() done early (PATCH_V20_ALERT_INIT_EARLY)");

    const esp_timer_create_args_t tick_args = {
        .callback = &lv_tick_cb,
        .name     = "lv_tick",
    };
    esp_timer_handle_t tick_timer;
    ESP_ERROR_CHECK(esp_timer_create(&tick_args, &tick_timer));
    ESP_ERROR_CHECK(esp_timer_start_periodic(tick_timer, 2000));
    check_heap("after lv_tick timer");

    xTaskCreateWithCaps(lvgl_handler_task, "lvgl_handler", 32768, NULL, 4, NULL,
                        MALLOC_CAP_SPIRAM);
    check_heap("after lvgl task create");

    /* Let LVGL run for a moment */
    vTaskDelay(pdMS_TO_TICKS(500));
    check_heap("after 500ms of LVGL");

    ESP_LOGI(TAG, "--- init WiFi from main task ---");
    if (wifi_manager_init() != ESP_OK) {
        ESP_LOGE(TAG, "WiFi init failed");
    } else {
        ESP_LOGI(TAG, "WiFi ready");
        sensor_receiver_init();  // ESP-NOW после Wi-Fi

        /* ---- mDNS: pogoda.local ---- */
        esp_err_t mdns_ret = mdns_init();
        if (mdns_ret == ESP_OK) {
            mdns_hostname_set("pogoda");
            mdns_instance_name_set("Pogoda Weather Station");
            mdns_service_add(NULL, "_http", "_tcp", 80, NULL, 0);
            ESP_LOGI(TAG, "mDNS: http://pogoda.local");
        } else {
            ESP_LOGW(TAG, "mDNS init failed: %s", esp_err_to_name(mdns_ret));
        }
    /* PATCH_V18_GEO_DEFER: geo_detect() runs in weather_task after just_conn.
       Avoids ~5s block on boot when geo provider is unreachable. */
    }
    check_heap("after wifi");
    log_heap("after wifi");
    init_sntp();
    check_heap("after sntp");

    /* PATCH_V18_OWM_KEY_EARLY: forecast overlay needs s_owm_key even if geo_detect fails */
    ui_set_coords(s_geo_lat, s_geo_lon, CONFIG_POGODA_OWM_API_KEY);

    xTaskCreateWithCaps(weather_task, "weather", 24576, NULL, 5, NULL, MALLOC_CAP_SPIRAM);
    xTaskCreate(clock_task, "clock", 4096, NULL, 3, NULL);
    check_heap("after clock task");
    check_heap("after weather task");

    /* Web UI: start HTTP server for station management */
    if (web_server_start() == ESP_OK) {
        ESP_LOGI(TAG, "Web server started");
    } else {
        ESP_LOGW(TAG, "Web server failed to start (non-fatal)");
    }

    ESP_LOGI(TAG, "=== Setup complete ===");
    /* PATCH_V22_CITYPICK_CB_DEDUP : callback already set after ui_init(), duplicate removed */
    /* PATCH_V20_ALERT_INIT_EARLY_REMOVED_LATE: alert_client_init() already called above, right after ui_init(). Do not call it twice. */
}

