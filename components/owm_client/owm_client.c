#include "owm_client.h"
#include "esp_http_client.h"
#include "esp_log.h"
#include "esp_crt_bundle.h"
#include "esp_heap_caps.h"
#include "cJSON.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <sys/time.h>
#include <time.h>
static const char *TAG = "OWM";
#define HTTP_BUF 4096
#define HTTP_BIG_BUF (24 * 1024)
#define WEATHERAPI_KEY "414a1122f4514a2fab994817261810"

/* --- Basic HTTP client --- */
typedef struct {
    char buf[HTTP_BUF];
    int  len;
} http_resp_t;

static esp_err_t http_evt(esp_http_client_event_t *ev) {
    http_resp_t *r = (http_resp_t *)ev->user_data;
    if (ev->event_id == HTTP_EVENT_ON_DATA && r) {
        if (r->len + ev->data_len < HTTP_BUF) {
            memcpy(r->buf + r->len, ev->data, ev->data_len);
            r->len += ev->data_len;
        }
    }
    return ESP_OK;
}

static esp_err_t http_get(const char *url, char *out, size_t out_size) {
struct timeval t0, t1;
gettimeofday(&t0, NULL);
http_resp_t r = {0};
esp_http_client_config_t cfg = {
.url               = url,
.event_handler     = http_evt,
.user_data         = &r,
.crt_bundle_attach = esp_crt_bundle_attach,
.timeout_ms        = 20000,
};
esp_http_client_handle_t h = esp_http_client_init(&cfg);
if (!h) return ESP_FAIL;
esp_err_t err = esp_http_client_perform(h);
gettimeofday(&t1, NULL);
int elapsed_ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_usec - t0.tv_usec) / 1000;
int status = esp_http_client_get_status_code(h);
esp_http_client_cleanup(h);
if (err != ESP_OK) {
    ESP_LOGW(TAG, "HTTP GET failed: url=%s, err=%s, elapsed=%dms", url, esp_err_to_name(err), elapsed_ms);
    return err;
}
if (status != 200) {
    ESP_LOGW(TAG, "HTTP GET bad status: url=%s, status=%d", url, status);
    return ESP_FAIL;
}
int n = r.len < (HTTP_BUF - 1) ? r.len : (HTTP_BUF - 1);
memcpy(out, r.buf, n);
out[n] = 0;
return ESP_OK;
}

/* --- Big HTTP client --- */
typedef struct {
    char  *buf;
    size_t cap;
    size_t len;
    bool   overflow;
} http_big_t;

static esp_err_t http_evt_big(esp_http_client_event_t *ev) {
    http_big_t *r = (http_big_t *)ev->user_data;
    if (ev->event_id == HTTP_EVENT_ON_DATA && r) {
        if (r->len + ev->data_len < r->cap) {
            memcpy(r->buf + r->len, ev->data, ev->data_len);
            r->len += ev->data_len;
        } else {
            r->overflow = true;
        }
    }
    return ESP_OK;
}

static esp_err_t http_get_big(const char *url, char *out, size_t out_size) {
struct timeval t0, t1;
gettimeofday(&t0, NULL);
http_big_t r = { .buf = out, .cap = out_size, .len = 0, .overflow = false };
esp_http_client_config_t cfg = {
.url               = url,
.event_handler     = http_evt_big,
.user_data         = &r,
.crt_bundle_attach = esp_crt_bundle_attach,
.timeout_ms        = 20000,
};
esp_http_client_handle_t h = esp_http_client_init(&cfg);
if (!h) return ESP_FAIL;
esp_err_t err = esp_http_client_perform(h);
gettimeofday(&t1, NULL);
int elapsed_ms = (t1.tv_sec - t0.tv_sec) * 1000 + (t1.tv_usec - t0.tv_usec) / 1000;
int status = esp_http_client_get_status_code(h);
esp_http_client_cleanup(h);
if (err != ESP_OK) {
    ESP_LOGW(TAG, "HTTP BIG GET failed: url=%s, err=%s, elapsed=%dms", url, esp_err_to_name(err), elapsed_ms);
    return err;
}
if (status != 200) {
    ESP_LOGW(TAG, "HTTP BIG GET bad status: url=%s, status=%d", url, status);
    return ESP_FAIL;
}
if (r.overflow) {
    ESP_LOGW(TAG, "HTTP BIG GET overflow: url=%s", url);
    return ESP_FAIL;
}
out[r.len] = 0;
return ESP_OK;
}

/* --- Helpers --- */
static int aqi_to_scale(int owm_aqi) {
    switch (owm_aqi) {
        case 1: return 42;
        case 2: return 75;
        case 3: return 110;
        case 4: return 160;
        case 5: return 250;
        default: return 0;
    }
}

static const char *aqi_text_ru(int owm_aqi) {
    switch (owm_aqi) {
        case 1: return "\xD0\xA5\xD0\xBE\xD1\x80\xD0\xBE\xD1\x88\xD0\xBE";
        case 2: return "\xD0\xA3\xD0\xBC\xD0\xB5\xD1\x80\xD0\xB5\xD0\xBD\xD0\xBD\xD0\xBE";
        case 3: return "\xD0\x92\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBD\xD0\xBE*";
        case 4: return "\xD0\x92\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBD\xD0\xBE";
        case 5: return "\xD0\x9E\xD1\x87. \xD0\xB2\xD1\x80\xD0\xB5\xD0\xB4\xD0\xBD\xD0\xBE";
        default: return "?";
    }
}

static void capitalize_utf8(char *s) {
    unsigned char b0 = (unsigned char)s[0];
    if (b0 == 0) return;
    if (b0 >= 'a' && b0 <= 'z') { s[0] = (char)(b0 - 32); return; }
    unsigned char b1 = (unsigned char)s[1];
    if (b0 == 0xD0 && b1 >= 0xB0 && b1 <= 0xBF) {
        s[1] = (char)(b1 - 0x20);
    } else if (b0 == 0xD1 && b1 >= 0x80 && b1 <= 0x8F) {
        s[0] = (char)0xD0;
        s[1] = (char)(b1 + 0x20);
    }
}

/* --- Fetch Current Weather & AQI --- */
esp_err_t owm_client_fetch_by_coord(const char *api_key, double lat, double lon, const char *lang, owm_weather_t *out) {
    if (!api_key || !out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    char url[512];
    snprintf(url, sizeof(url),
        "https://api.openweathermap.org/data/2.5/weather"
        "?lat=%.4f&lon=%.4f&appid=%s&units=metric&lang=%s",
        lat, lon, api_key, lang ? lang : "en");

    char *body = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM);
    if (!body) return ESP_ERR_NO_MEM;

    esp_err_t aqi_err = http_get(url, body, HTTP_BUF);
if (aqi_err == ESP_OK) {
    cJSON *root = cJSON_Parse(body);
        if (root) {
            cJSON *main = cJSON_GetObjectItem(root, "main");
            if (main) {
                cJSON *t = cJSON_GetObjectItem(main, "temp");
                cJSON *f = cJSON_GetObjectItem(main, "feels_like");
                cJSON *h = cJSON_GetObjectItem(main, "humidity");
                cJSON *p = cJSON_GetObjectItem(main, "pressure");
                cJSON *p_grd = cJSON_GetObjectItem(main, "grnd_level");
                if (cJSON_IsNumber(t)) out->temp_c = (float)t->valuedouble;
                if (cJSON_IsNumber(f)) out->feels_like_c = (float)f->valuedouble;
                if (cJSON_IsNumber(h)) out->humidity = h->valueint;
                
                if (cJSON_IsNumber(p_grd) && p_grd->valuedouble > 0) {
                    out->pressure_mmhg = (int)(p_grd->valuedouble * 0.750062 + 0.5);
                } else if (cJSON_IsNumber(p) && p->valuedouble > 0) {
                    out->pressure_mmhg = (int)(p->valuedouble * 0.750062 + 0.5);
                }
            }
            
            cJSON *wind = cJSON_GetObjectItem(root, "wind");
            if (wind) {
                cJSON *w = cJSON_GetObjectItem(wind, "speed");
                if (cJSON_IsNumber(w)) out->wind_ms = (float)w->valuedouble;
            }

            cJSON *vis = cJSON_GetObjectItem(root, "visibility");
            if (cJSON_IsNumber(vis)) out->visibility_km = (float)vis->valuedouble / 1000.0f;

            cJSON *weather = cJSON_GetObjectItem(root, "weather");
            if (cJSON_IsArray(weather) && cJSON_GetArraySize(weather) > 0) {
                cJSON *w0 = cJSON_GetArrayItem(weather, 0);
                if (w0) {
                    cJSON *desc = cJSON_GetObjectItem(w0, "description");
                    cJSON *icon = cJSON_GetObjectItem(w0, "icon");
                    if (cJSON_IsString(desc)) {
                        strncpy(out->condition, desc->valuestring, sizeof(out->condition) - 1);
                        capitalize_utf8(out->condition);
                    }
                    if (cJSON_IsString(icon)) strncpy(out->icon_code, icon->valuestring, sizeof(out->icon_code) - 1);
                }
            }
            cJSON *name = cJSON_GetObjectItem(root, "name");
            if (cJSON_IsString(name)) strncpy(out->city, name->valuestring, sizeof(out->city) - 1);
            
            
    /* Parse sunrise/sunset */
    cJSON *sys = cJSON_GetObjectItem(root, "sys");
    if (sys) {
        cJSON *sr = cJSON_GetObjectItem(sys, "sunrise");
        cJSON *ss = cJSON_GetObjectItem(sys, "sunset");
        if (sr) out->sunrise = (int64_t)sr->valueint;
        if (ss) out->sunset = (int64_t)ss->valueint;
    }

    cJSON_Delete(root);
        }
    } else {
    ESP_LOGW(TAG, "Air Pollution: HTTP failed: %s (errno=%d)", esp_err_to_name(aqi_err), errno);
}
free(body);

    /* Air Pollution */
    vTaskDelay(pdMS_TO_TICKS(500));
    snprintf(url, sizeof(url),
        "https://api.openweathermap.org/data/2.5/air_pollution?lat=%.4f&lon=%.4f&appid=%s",
        lat, lon, api_key);
body = heap_caps_malloc(HTTP_BUF, MALLOC_CAP_SPIRAM);
    if (body) {
        esp_err_t aqi_err = http_get(url, body, HTTP_BUF);
if (aqi_err == ESP_OK) {
    cJSON *root = cJSON_Parse(body);
            if (root) {
                cJSON *list = cJSON_GetObjectItem(root, "list");
                if (cJSON_IsArray(list) && cJSON_GetArraySize(list) > 0) {
                    cJSON *item = cJSON_GetArrayItem(list, 0);
                    cJSON *m2 = cJSON_GetObjectItem(item, "main");
                    if (m2) {
                        cJSON *aqi = cJSON_GetObjectItem(m2, "aqi");
                        if (cJSON_IsNumber(aqi)) {
                            int k = aqi->valueint;
                            out->aqi = aqi_to_scale(k);
                            strncpy(out->aqi_text, aqi_text_ru(k), sizeof(out->aqi_text) - 1);
                        }
                    }
                    cJSON *comp = cJSON_GetObjectItem(item, "components");
                    if (comp) {
                        cJSON *pm2 = cJSON_GetObjectItem(comp, "pm2_5");
                        cJSON *pm10 = cJSON_GetObjectItem(comp, "pm10");
                        cJSON *no2 = cJSON_GetObjectItem(comp, "no2");
                        cJSON *o3 = cJSON_GetObjectItem(comp, "o3");
                        cJSON *so2 = cJSON_GetObjectItem(comp, "so2");
                        cJSON *co = cJSON_GetObjectItem(comp, "co");
                        if (cJSON_IsNumber(pm2)) out->pm2_5 = (int)(pm2->valuedouble + 0.5);
                        if (cJSON_IsNumber(pm10)) out->pm10 = (int)(pm10->valuedouble + 0.5);
                        if (cJSON_IsNumber(no2)) out->no2 = (int)(no2->valuedouble + 0.5);
                        if (cJSON_IsNumber(o3)) out->o3 = (int)(o3->valuedouble + 0.5);
                        if (cJSON_IsNumber(so2)) out->so2 = (int)(so2->valuedouble + 0.5);
                        if (cJSON_IsNumber(co)) out->co = (int)(co->valuedouble + 0.5);
                    }
                }
                cJSON_Delete(root);
            }
        } else {
    ESP_LOGW(TAG, "Air Pollution: HTTP failed: %s (errno=%d)", esp_err_to_name(aqi_err), errno);
}
free(body);
    }
    
    out->uvi = 0; 
    return ESP_OK;
}

esp_err_t owm_client_fetch(const char *api_key, const char *city, const char *lang, owm_weather_t *out) {
    (void)city;
    return owm_client_fetch_by_coord(api_key, 55.9155, 37.8263, lang, out);
}

/* --- Fetch 72h History (WeatherAPI) --- */
esp_err_t owm_client_fetch_history(const char *api_key, double lat, double lon, owm_history_t *out) {
    ESP_LOGI(TAG, "Fetching WeatherAPI history...");
    if (!out) return ESP_ERR_INVALID_ARG;
    memset(out, 0, sizeof(*out));

    time_t now = time(NULL);
    struct tm *t = localtime(&now);
    char dt[16], end_dt[16];
    strftime(dt, sizeof(dt), "%Y-%m-%d", t);
    
    time_t past = now - (2 * 86400);
    struct tm *tp = localtime(&past);
    strftime(end_dt, sizeof(end_dt), "%Y-%m-%d", tp);

    char url[512];
    snprintf(url, sizeof(url),
        "https://api.weatherapi.com/v1/history.json?key=%s&q=%.4f,%.4f&dt=%s&end_dt=%s",
        WEATHERAPI_KEY, lat, lon, end_dt, dt);

    char *body = heap_caps_malloc(HTTP_BIG_BUF, MALLOC_CAP_SPIRAM);
    if (!body) body = malloc(HTTP_BIG_BUF);
    if (!body) return ESP_ERR_NO_MEM;

    esp_err_t err = http_get_big(url, body, HTTP_BIG_BUF);
    if (err != ESP_OK) { 
        ESP_LOGE(TAG, "WeatherAPI HTTP failed: %s", esp_err_to_name(err));
        free(body); return err; 
    }

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) return ESP_FAIL;

    cJSON *forecast = cJSON_GetObjectItem(root, "forecast");
    cJSON *forecastday = forecast ? cJSON_GetObjectItem(forecast, "forecastday") : NULL;
    if (!cJSON_IsArray(forecastday)) { cJSON_Delete(root); return ESP_FAIL; }

    int count = 0;
    int n_days = cJSON_GetArraySize(forecastday);
    for (int d = 0; d < n_days && count < 72; d++) {
        cJSON *day = cJSON_GetArrayItem(forecastday, d);
        cJSON *hours = cJSON_GetObjectItem(day, "hour");
        if (!cJSON_IsArray(hours)) continue;

        int n_hours = cJSON_GetArraySize(hours);
        for (int h = 0; h < n_hours && count < 72; h++) {
            cJSON *hour = cJSON_GetArrayItem(hours, h);
            cJSON *hum = cJSON_GetObjectItem(hour, "humidity");
            cJSON *press = cJSON_GetObjectItem(hour, "pressure_mb");

            if (cJSON_IsNumber(hum)) out->humidity[count] = hum->valueint;
            if (cJSON_IsNumber(press)) {
                out->pressure[count] = (int)(press->valuedouble * 0.750062 + 0.5);
            }
            count++;
        }
    }
    out->count = count;

    cJSON_Delete(root);
    ESP_LOGI(TAG, "WeatherAPI history fetched: %d points", out->count);
    return ESP_OK;
}

/* --- Fetch 5-day Forecast (OWM) --- */
static void date_from_unix(int64_t ts_local, int *year, int *month, int *day, int *dow) {
    int64_t days = (ts_local >= 0) ? ts_local / 86400 : (ts_local - 86399) / 86400;
    *dow = (int)((days + 4) % 7); if (*dow < 0) *dow += 7;
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    unsigned doe = (unsigned)(z - era * 146097);
    unsigned yoe = (doe - doe/1460 + doe/36524 - doe/146096) / 365;
    int64_t y = (int64_t)yoe + era * 400;
    unsigned doy = doe - (365*yoe + yoe/4 - yoe/100);
    unsigned mp = (5*doy + 2)/153;
    unsigned d = doy - (153*mp+2)/5 + 1;
    unsigned m = mp + (mp < 10 ? 3 : -9);
    y += (m <= 2);
    *year = (int)y; *month = (int)m; *day = (int)d;
}

static const char *DOW_RU[] = {
    "\xD0\x92\xD0\xA1", "\xD0\x9F\xD0\x9D", "\xD0\x92\xD0\xA2",
    "\xD0\xA1\xD0\xA0", "\xD0\xA7\xD0\xA2", "\xD0\x9F\xD0\xA2",
    "\xD0\xA1\xD0\x91"
};

typedef struct {
    int64_t day_start;
    int     tmax, tmin;
    bool    has_day, has_night;
    uint8_t precip;
    uint8_t wind_ms;
    uint32_t humid_sum;
    uint8_t  humid_cnt;
    char    icon[8];
    int     icon_score;
} agg_day_t;

esp_err_t owm_client_fetch_forecast(const char *api_key, double lat, double lon,
                                     const char *lang, forecast_day_t *out,
                                     int count, int *got) {
    if (!api_key || !out || !got || count < 1) return ESP_ERR_INVALID_ARG;
    *got = 0;
    memset(out, 0, sizeof(*out) * (size_t)count);

    char url[512];
    snprintf(url, sizeof(url),
        "https://api.openweathermap.org/data/2.5/forecast"
        "?lat=%.4f&lon=%.4f&appid=%s&units=metric&lang=%s&cnt=40",
        lat, lon, api_key, lang ? lang : "en");

    char *body = heap_caps_malloc(HTTP_BIG_BUF, MALLOC_CAP_SPIRAM);
    if (!body) body = malloc(HTTP_BIG_BUF);
    if (!body) return ESP_ERR_NO_MEM;
    esp_err_t err = http_get_big(url, body, HTTP_BIG_BUF);
    if (err != ESP_OK) { 
        ESP_LOGE(TAG, "WeatherAPI HTTP failed: %s", esp_err_to_name(err));
        free(body); return err; 
    }

    cJSON *root = cJSON_Parse(body);
    free(body);
    if (!root) return ESP_FAIL;

    cJSON *jcity = cJSON_GetObjectItem(root, "city");
    cJSON *jtz   = jcity ? cJSON_GetObjectItem(jcity, "timezone") : NULL;
    int tz = (jtz && cJSON_IsNumber(jtz)) ? jtz->valueint : 0;

    cJSON *jlist = cJSON_GetObjectItem(root, "list");
    if (!cJSON_IsArray(jlist)) { cJSON_Delete(root); return ESP_FAIL; }

    agg_day_t agg[8] = {0};
    int nagg = 0;
    int ln = cJSON_GetArraySize(jlist);
    for (int i = 0; i < ln && nagg < 8; i++) {
        cJSON *it = cJSON_GetArrayItem(jlist, i);
        cJSON *jdt = cJSON_GetObjectItem(it, "dt");
        cJSON *jm  = cJSON_GetObjectItem(it, "main");
        cJSON *jh  = jm ? cJSON_GetObjectItem(jm, "humidity") : NULL;
        cJSON *jwind = cJSON_GetObjectItem(it, "wind");
        cJSON *jws = jwind ? cJSON_GetObjectItem(jwind, "speed") : NULL;
        cJSON *jt  = jm ? cJSON_GetObjectItem(jm, "temp") : NULL;
        cJSON *jp  = cJSON_GetObjectItem(it, "pop");
        cJSON *jw  = cJSON_GetObjectItem(it, "weather");
        if (!cJSON_IsNumber(jdt) || !cJSON_IsNumber(jt)) continue;

        int64_t ts_local  = (int64_t)jdt->valuedouble + tz;
        int64_t day_start = (ts_local >= 0 ? ts_local / 86400 : (ts_local - 86399) / 86400) * 86400;
        int hour = (int)(((ts_local % 86400) + 86400) % 86400 / 3600);

        int a = -1;
        for (int k = 0; k < nagg; k++) if (agg[k].day_start == day_start) { a = k; break; }
        if (a < 0) { a = nagg++; agg[a].day_start = day_start; agg[a].icon_score = -1; }

        double tv = jt->valuedouble;
        int t = (int)(tv >= 0 ? tv + 0.5 : tv - 0.5);
        if (cJSON_IsNumber(jh)) {
            agg[a].humid_sum += jh->valueint;
            agg[a].humid_cnt++;
        }

        if (cJSON_IsNumber(jws)) {
            uint8_t w = (uint8_t)(jws->valuedouble + 0.5);
            if (w > agg[a].wind_ms) agg[a].wind_ms = w;
        }

        if (hour >= 9 && hour <= 18) {
            if (!agg[a].has_day || t > agg[a].tmax) agg[a].tmax = t;
            agg[a].has_day = true;
        } else {
            if (!agg[a].has_night || t < agg[a].tmin) agg[a].tmin = t;
            agg[a].has_night = true;
        }

        if (cJSON_IsNumber(jp)) {
            uint8_t p = (uint8_t)(jp->valuedouble * 100.0 + 0.5);
            if (p > agg[a].precip) agg[a].precip = p;
        }

        int score = (hour >= 12 && hour <= 15) ? 2 : (hour >= 6 && hour <= 18 ? 1 : 0);
        if (score > agg[a].icon_score && cJSON_IsArray(jw)) {
            cJSON *w0 = cJSON_GetArrayItem(jw, 0);
            cJSON *ji = w0 ? cJSON_GetObjectItem(w0, "icon") : NULL;
            if (cJSON_IsString(ji)) {
                strncpy(agg[a].icon, ji->valuestring, 7); agg[a].icon[7] = 0;
                agg[a].icon_score = score;
            }
        }
    }

    int n = nagg < count ? nagg : count;
    for (int i = 0; i < n; i++) {
        int Y, M, D, W;
        date_from_unix(agg[i].day_start, &Y, &M, &D, &W);
        snprintf(out[i].date, sizeof(out[i].date), "%02u.%02u", (unsigned)(D % 100), (unsigned)(M % 100));
        strncpy(out[i].dow, DOW_RU[W], sizeof(out[i].dow) - 1); out[i].dow[sizeof(out[i].dow) - 1] = 0;
        out[i].tmax   = (int8_t)(agg[i].has_day   ? agg[i].tmax : agg[i].tmin);
        out[i].tmin   = (int8_t)(agg[i].has_night ? agg[i].tmin : agg[i].tmax);
        out[i].precip = agg[i].precip;
        out[i].wind_ms = agg[i].wind_ms;
        out[i].humidity = agg[i].humid_cnt ? (agg[i].humid_sum / agg[i].humid_cnt) : 0;
        strncpy(out[i].icon_code, agg[i].icon, 7); out[i].icon_code[7] = 0;
        out[i].is_today = (i == 0);
    }
    *got = n;
    cJSON_Delete(root);
    return ESP_OK;
}