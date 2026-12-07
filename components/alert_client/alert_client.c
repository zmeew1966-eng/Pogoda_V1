#include "alert_client.h"
#include "esp_http_client.h"
#include "esp_crt_bundle.h"
#include "esp_log.h"
#include "nvs_flash.h"
#include "nvs.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/semphr.h"
#include "esp_heap_caps.h"
#include <string.h>
#include <stdbool.h>
#include <stdlib.h>
#include <time.h>
#include <ctype.h>

static const char *TAG = "ALERT";
static void build_region_variants(const char *region);
#define ALERT_INJECT_TEST  0  /* Set to 1 only for UI debugging */  /* Set to 0 after UI test */
static const char *URL_ATOM = "https://meteoinfo.ru/hmc-output/cap/cap-feed/ru/atom.xml";

static alert_t s_active[ALERT_MAX_ACTIVE];
static int s_active_n = 0;
static SemaphoreHandle_t s_mtx = NULL;
static volatile bool s_ui_dirty = false;

static TaskHandle_t s_alert_task = NULL;
static TaskHandle_t s_nvs_task = NULL;
static volatile bool s_nvs_dirty = false;

/* Forward declaration: alert_nvs_task Р С•Р С—РЎР‚Р ВµР Т‘Р ВµР В»РЎРЏР ВµРЎвЂљРЎРѓРЎРЏ Р Р…Р С‘Р В¶Р Вµ alert_client_init */
static void alert_nvs_task(void *arg);

#define MAX_READ_IDS 10
static char s_read_ids[MAX_READ_IDS][ALERT_ID_LEN];
static int s_read_n = 0;
/* v19.0: region filter (UTF-8 substring to match in areaDesc). Default = "Р СљР С•РЎРѓР С”Р Р†". */
static char s_region_ru[64] = "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2";  /* "Москв" */  /* "Р СљР С•РЎРѓР С”Р Р†" */

static char *s_atom_buf = NULL;
static char *s_cap_buf = NULL;
#define ATOM_BUF_SIZE (512 * 1024)   /* PATCH_V20_ALERT_BUF_512K: was 64K, feed grew to ~245K */
#define CAP_BUF_SIZE  (64 * 1024)    /* PATCH_V20_ALERT_BUF_512K: was 32K */

static void load_nvs(void) {
    nvs_handle_t h;
    if (nvs_open("alerts", NVS_READONLY, &h) == ESP_OK) {
        size_t sz = sizeof(s_read_ids);
        nvs_get_blob(h, "read_ids", s_read_ids, &sz);
        s_read_n = sz / ALERT_ID_LEN;
        if (s_read_n > MAX_READ_IDS) s_read_n = MAX_READ_IDS;
        nvs_close(h);
    }
    ESP_LOGI(TAG, "NVS load: read_n=%d", s_read_n);
}

static void save_nvs(void) {
    nvs_handle_t h;
    if (nvs_open("alerts", NVS_READWRITE, &h) == ESP_OK) {
        nvs_set_blob(h, "read_ids", s_read_ids, s_read_n * ALERT_ID_LEN);
        nvs_commit(h);
        nvs_close(h);
    }
}


/* PATCH_V21_SAFE_COPY: bounded string copy without snprintf truncation warnings */
static void safe_copy(char *dst, size_t dst_sz, const char *src) {
    if (!src || !dst || dst_sz == 0) return;
    size_t slen = strlen(src);
    if (slen >= dst_sz) slen = dst_sz - 1;
    memcpy(dst, src, slen);
    dst[slen] = '\0';
}
/* PATCH_V21_ALERT_REGION_ALIAS: region name normalization for CAP matching.
 * Generates search variants from short region name (e.g. "Челябинск" ->
 * "Челябинск", "Челябинская", "Челябинский") and handles special cases
 * (Карел->Карелия, ХМАО->Ханты, ЯНАО->Ямал, Ленинград->Санкт-Петербург,
 *  Москв->Московск).
 */
#define MAX_REGION_VARIANTS 4
static char s_region_variants[MAX_REGION_VARIANTS][64];
static int s_region_variants_n = 0;

static bool ends_with_utf8(const char *s, const char *suffix) {
    size_t slen = strlen(s);
    size_t suflen = strlen(suffix);
    if (slen < suflen) return false;
    return memcmp(s + slen - suflen, suffix, suflen) == 0;
}

static void build_region_variants(const char *region) {
    s_region_variants_n = 0;
    if (!region || !region[0]) return;

    /* Special aliases table (short_name -> extra CAP pattern) */
    typedef struct { const char *sn; const char *alias; } alias_t;
    static const alias_t aliases[] = {
        {"\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xB2",
         "\xD0\x9C\xD0\xBE\xD1\x81\xD0\xBA\xD0\xBE\xD0\xB2\xD1\x81\xD0\xBA"},   /* Москв -> Московск */
        {"\xD0\x9B\xD0\xB5\xD0\xBD\xD0\xB8\xD0\xBD\xD0\xB3\xD1\x80\xD0\xB0\xD0\xB4",
         "\xD0\xA1\xD0\xB0\xD0\xBD\xD0\xBA\xD1\x82-\xD0\x9F\xD0\xB5\xD1\x82\xD0\xB5\xD1\x80\xD0\xB1\xD1\x83\xD1\x80\xD0\xB3"}, /* Ленинград -> Санкт-Петербург */
        {"\xD0\x9A\xD0\xB0\xD1\x80\xD0\xB5\xD0\xBB",
         "\xD0\x9A\xD0\xB0\xD1\x80\xD0\xB5\xD0\xBB\xD0\xB8\xD1\x8F"},   /* Карел -> Карелия */
        {"\xD0\xA5\xD0\x9C\xD0\x90\xD0\x9E",
         "\xD0\xA5\xD0\xB0\xD0\xBD\xD1\x82\xD1\x8B"},                  /* ХМАО -> Ханты */
        {"\xD0\xAF\xD0\x9D\xD0\x90\xD0\x9E",
         "\xD0\xAF\xD0\xBC\xD0\xB0\xD0\xBB"},                          /* ЯНАО -> Ямал */
        {NULL, NULL}
    };
    for (int i = 0; aliases[i].sn; i++) {
        if (strcmp(region, aliases[i].sn) == 0) {
            safe_copy(s_region_variants[s_region_variants_n++], sizeof(s_region_variants[0]), region);
            s_region_variants[s_region_variants_n-1][63] = 0;
            safe_copy(s_region_variants[s_region_variants_n++], sizeof(s_region_variants[0]), aliases[i].alias);
            s_region_variants[s_region_variants_n-1][63] = 0;
            return;
        }
    }

    /* Variant 1: original */
    strncpy(s_region_variants[0], region, 63);
    s_region_variants[0][63] = 0;
    s_region_variants_n = 1;

    size_t len = strlen(region);
    if (len < 2) return;

    /* UTF-8 suffixes */
    static const char utf8_k[]  = "\xD0\xBA";          /* к  */
    static const char utf8_sk[] = "\xD1\x81\xD0\xBA";  /* ск */
    static const char suf_kaya[] = "\xD0\xBA\xD0\xB0\xD1\x8F";  /* кая */
    static const char suf_kiy[]  = "\xD0\xBA\xD0\xB8\xD0\xB9";  /* кий */

    char base[64];
    safe_copy(base, sizeof(base), region);
    base[63] = 0;

    if (ends_with_utf8(base, utf8_sk)) {
        base[len - 2] = '\0';   /* remove trailing 'к', keep 'с' */
    } else if (ends_with_utf8(base, utf8_k)) {
        base[len - 2] = '\0';   /* remove trailing 'к' */
    }

    /* Variant 2: base + "кая"  ->  "ская" */
    char v1[64];
    safe_copy(v1, sizeof(v1), base);
    strncat(v1, suf_kaya, 63 - strlen(v1));
    if (s_region_variants_n < MAX_REGION_VARIANTS) {
        safe_copy(s_region_variants[s_region_variants_n++], sizeof(s_region_variants[0]), v1);
        s_region_variants[s_region_variants_n-1][63] = 0;
    }

    /* Variant 3: base + "кий"  ->  "ский" */
    char v2[64];
    safe_copy(v2, sizeof(v2), base);
    strncat(v2, suf_kiy, 63 - strlen(v2));
    if (s_region_variants_n < MAX_REGION_VARIANTS) {
        safe_copy(s_region_variants[s_region_variants_n++], sizeof(s_region_variants[0]), v2);
        s_region_variants[s_region_variants_n-1][63] = 0;
    }
}
void alert_client_set_region(const char *region_ru) {
    if (!region_ru || !region_ru[0]) return;
    if (!s_mtx) return;
    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        strncpy(s_region_ru, region_ru, sizeof(s_region_ru) - 1);
        s_region_ru[sizeof(s_region_ru) - 1] = 0;
        build_region_variants(region_ru);  /* PATCH_V21: build search variants */
        xSemaphoreGive(s_mtx);
    }
    s_ui_dirty = true; /* region set */
}
    
static bool is_read(const char *id) {
    for (int i = 0; i < s_read_n; i++) {
        if (strcmp(s_read_ids[i], id) == 0) return true;
    }
    return false;
}

/* Р СћР С•Р В»РЎРЉР С”Р С• Р Р† Р С—Р В°Р СРЎРЏРЎвЂљРЎРЉ. Р вЂ”Р В°Р С—Р С‘РЎРѓРЎРЉ Р Р† NVS РІР‚вЂќ Р С•РЎвЂљР Т‘Р ВµР В»РЎРЉР Р…Р С•Р в„– Р В·Р В°Р Т‘Р В°РЎвЂЎР ВµР в„– (DRAM stack),
 * РЎвЂљ.Р С”. Р Р†РЎвЂ№Р В·Р С•Р Р† Р С‘Р В· LVGL (PSRAM stack) РІвЂ вЂ™ spi_flash assert */
static void add_read_mem(const char *id) {
    if (is_read(id)) return;
    if (s_read_n < MAX_READ_IDS) {
        strncpy(s_read_ids[s_read_n++], id, ALERT_ID_LEN - 1);
    } else {
        memmove(s_read_ids[0], s_read_ids[1], (MAX_READ_IDS - 1) * ALERT_ID_LEN);
        strncpy(s_read_ids[MAX_READ_IDS - 1], id, ALERT_ID_LEN - 1);
    }
}

/* Р СџРЎР‚Р С•РЎРѓРЎвЂљР ВµР в„–РЎв‚¬Р С‘Р в„– Р С—Р В°РЎР‚РЎРѓР ВµРЎР‚: Р Т‘Р С•РЎРѓРЎвЂљР В°Р ВµРЎвЂљ РЎвЂљР ВµР С”РЎРѓРЎвЂљ Р СР ВµР В¶Р Т‘РЎС“ <tag> Р С‘ </tag> */
static bool extract_tag(const char *buf, const char *tag, char *out, size_t out_sz) {
    char open[64], close[64];
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    const char *p1 = strstr(buf, open);
    if (!p1) return false;
    p1 += strlen(open);
    const char *p2 = strstr(p1, close);
    if (!p2) return false;
    size_t len = p2 - p1;
    if (len >= out_sz) len = out_sz - 1;
    memcpy(out, p1, len);
    out[len] = '\0';
    return true;
}

/* Р вЂќР ВµР С”Р С•Р Т‘Р С‘РЎР‚РЎС“Р ВµРЎвЂљ Р В±Р В°Р В·Р С•Р Р†РЎвЂ№Р Вµ XML-РЎРѓРЎС“РЎвЂ°Р Р…Р С•РЎРѓРЎвЂљР С‘ */
static void xml_unescape(char *s) {
    char *src = s, *dst = s;
    while (*src) {
        if (strncmp(src, "&lt;", 4) == 0) { *dst++ = '<'; src += 4; }
        else if (strncmp(src, "&gt;", 4) == 0) { *dst++ = '>'; src += 4; }
        else if (strncmp(src, "&amp;", 5) == 0) { *dst++ = '&'; src += 5; }
        else if (strncmp(src, "&quot;", 6) == 0) { *dst++ = '"'; src += 6; }
        else if (strncmp(src, "&apos;", 6) == 0) { *dst++ = '\''; src += 6; }
        else { *dst++ = *src++; }
    }
    *dst = '\0';
}

static time_t parse_iso_time(const char *s) {
    struct tm tm = {0};
    int off_h = 0, off_m = 0;
    char sign = '+';
    /* Р СџРЎР‚Р С•Р В±РЎС“Р ВµР С РЎРѓ offset: +HH:MM Р С‘Р В»Р С‘ -HH:MM */
    int n = sscanf(s, "%d-%d-%dT%d:%d:%d%c%d:%d",
                   &tm.tm_year, &tm.tm_mon, &tm.tm_mday,
                   &tm.tm_hour, &tm.tm_min, &tm.tm_sec,
                   &sign, &off_h, &off_m);
    if (n < 6) return 0;
    tm.tm_year -= 1900; tm.tm_mon -= 1;
    time_t t = timegm(&tm);
    if (n >= 9) {
        int off = off_h * 3600 + off_m * 60;
        if (sign == '-') off = -off;
        t -= off;
    }
    /* n == 6 (Р Р…Р ВµРЎвЂљ offset Р С‘Р В»Р С‘ Z) РІР‚вЂќ РЎРѓРЎвЂЎР С‘РЎвЂљР В°Р ВµР С UTC */
    return t;
}

static bool http_get(const char *url, char *buf, size_t max_len) {
ESP_LOGI(TAG, "HTTP GET start: %s", url);
esp_http_client_config_t cfg = { .url = url, .timeout_ms = 20000, .crt_bundle_attach = esp_crt_bundle_attach };
esp_http_client_handle_t c = esp_http_client_init(&cfg);
if (!c) { ESP_LOGW(TAG, "HTTP GET: init failed"); return false; }
if (esp_http_client_open(c, 0) != ESP_OK) {
    ESP_LOGW(TAG, "HTTP GET: open failed for %s", url);
    esp_http_client_cleanup(c);
    return false;
}
esp_http_client_fetch_headers(c);
size_t total = 0;
while (total < max_len - 1) {
    int r = esp_http_client_read(c, buf + total, max_len - 1 - total);
    if (r <= 0) {
        if (r == 0 && total == 0) {
            ESP_LOGW(TAG, "HTTP GET: read timeout (r=0, total=0) url=%s", url);
        }
        break;
    }
    total += r;
}
buf[total] = '\0';
esp_http_client_close(c);
esp_http_client_cleanup(c);
ESP_LOGI(TAG, "HTTP GET done: total=%zu bytes, url=%s", total, url);
return total > 0;
}

static void parse_cap(const char *url, alert_t *out) {
    ESP_LOGI(TAG, "parse_cap: fetching %s", url);
if (!http_get(url, s_cap_buf, CAP_BUF_SIZE)) {
    ESP_LOGW(TAG, "parse_cap: HTTP failed for %s", url);
    return;
}
    
    char tmp[64];
    if (extract_tag(s_cap_buf, "msgType", tmp, sizeof(tmp))) {
        if (strcmp(tmp, "Cancel") == 0) return;
    }
    
    if (!extract_tag(s_cap_buf, "event", out->event, sizeof(out->event))) return;
    extract_tag(s_cap_buf, "areaDesc", out->area, sizeof(out->area));
    
    if (extract_tag(s_cap_buf, "severity", tmp, sizeof(tmp))) {
        if (strcmp(tmp, "Extreme") == 0) out->severity = 3;
        else if (strcmp(tmp, "Severe") == 0) out->severity = 2;
        else out->severity = 1;
    } else out->severity = 1;

    if (extract_tag(s_cap_buf, "description", out->description, sizeof(out->description))) {
        xml_unescape(out->description);
        if (strlen(out->description) > 495) {
            strcpy(out->description + 495, "...");
        }
    }

    if (extract_tag(s_cap_buf, "effective", tmp, sizeof(tmp))) out->effective = parse_iso_time(tmp);
    if (extract_tag(s_cap_buf, "expires", tmp, sizeof(tmp))) out->expires = parse_iso_time(tmp);

    // ID Р С‘Р В· URL: "20261026064241-0268081"
    const char *fname = strrchr(url, '/');
    if (fname) {
        fname++;
        const char *ext = strstr(fname, ".xml");
        if (ext) {
            size_t len = ext - fname;
            if (len >= ALERT_ID_LEN) len = ALERT_ID_LEN - 1;
            memcpy(out->id, fname, len);
            out->id[len] = '\0';
        }
    }
}

/* PATCH_V18_ALERT_REGION: bounded substring finder, and Moscow-region test
   restricted to the current <entry>'s <summary> body. */
static const char *mem_find(const char *hay, size_t hlen, const char *needle) {
    size_t nlen = strlen(needle);
    if (hlen < nlen) return NULL;
    for (size_t i = 0; i + nlen <= hlen; i++) {
        if (memcmp(hay + i, needle, nlen) == 0) return hay + i;
    }
    return NULL;
}

static bool entry_matches_region(const char *entry) {
    const char *open = strstr(entry, "<summary");
    if (!open) return false;
    const char *gt = strchr(open, '>');
    if (!gt) return false;
    const char *body = gt + 1;
    const char *close = strstr(body, "</summary>");
    if (!close) return false;
    size_t len = (size_t)(close - body);
    bool res = false;
    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        /* PATCH_V21: search all generated variants */
        for (int i = 0; i < s_region_variants_n; i++) {
            if (mem_find(body, len, s_region_variants[i]) != NULL) {
                res = true;
                break;
            }
        }
        xSemaphoreGive(s_mtx);
    }
    return res;
}
static void poll_once(void) {
    ESP_LOGI(TAG, "poll_once: fetching atom.xml");
ESP_LOGI(TAG, "poll_once: fetching atom.xml");
if (!http_get(URL_ATOM, s_atom_buf, ATOM_BUF_SIZE)) {
        ESP_LOGW(TAG, "HTTP failed for atom.xml");
        return;
    }

    time_t now = time(NULL);
    int found = 0;
    int iter = 0;
    char *entry = strstr(s_atom_buf, "<entry>");

    while (entry && found < ALERT_MAX_ACTIVE) {
        /* Р ВРЎвЂ°Р ВµР С РЎРѓР В»Р ВµР Т‘РЎС“РЎР‹РЎвЂ°Р С‘Р в„– <entry> Р СџР С›Р РЋР вЂєР вЂў РЎвЂљР ВµР С”РЎС“РЎвЂ°Р ВµР С–Р С•, Р С‘Р Р…Р В°РЎвЂЎР Вµ Р В±Р ВµРЎРѓР С”Р С•Р Р…Р ВµРЎвЂЎР Р…РЎвЂ№Р в„– РЎвЂ Р С‘Р С”Р В» */
        char *next = strstr(entry + 7, "<entry>");
        char *summary = strstr(entry, "<summary");
        if (!summary || (next && summary > next)) { entry = next; continue; }

        /* Р В Р В°Р В· Р Р† 10 Р С‘РЎвЂљР ВµРЎР‚Р В°РЎвЂ Р С‘Р в„– Р С•РЎвЂљР Т‘Р В°РЎвЂР С CPU, РЎвЂЎРЎвЂљР С•Р В±РЎвЂ№ IDLE0 Р С‘ WDT Р Р…Р Вµ РЎРѓРЎвЂљРЎР‚Р В°Р Т‘Р В°Р В»Р С‘ */
        if (++iter % 10 == 0) {
            vTaskDelay(pdMS_TO_TICKS(1));
        }

        if (entry_matches_region(entry)) { /* PATCH_V18_ALERT_REGION_USE */
            /* PATCH_V18_ALERT_LINK: related link is BEFORE summary in atom.xml,
               so search from entry start (not summary). */
            char *link = strstr(entry, "rel=\"related\"");
            if (!link) {
                ESP_LOGW(TAG, "  Moscow entry: related link not found");
            } else if (next && link > next) {
                ESP_LOGW(TAG, "  Moscow entry: related link outside entry");
                link = NULL;
            }
            if (link) {
                char *href = strstr(link, "href=\"");
                if (href) {
                    href += 6;
                    char *end = strchr(href, '"');
                    if (end) {
                        char url[256];
                        size_t len = end - href;
                        if (len < sizeof(url)) {
                            memcpy(url, href, len);
                            url[len] = '\0';
                            
                            alert_t a = {0};
                            parse_cap(url, &a);
                            
                            if (a.id[0] && a.expires > now) {
                                a.is_read = is_read(a.id);
                                /* PATCH_V18_ALERT_DIAG: diagnostic per hit */
                                ESP_LOGI(TAG, "  hit: id=%s event=^%s^ area=^%s^ sev=%d is_read=%d",
                                     a.id, a.event, a.area, a.severity, a.is_read);
                                /* PATCH_V21: check area against current region variants instead of hardcoded "Моск" */
        bool area_matches_current = false;
        if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
            for (int i = 0; i < s_region_variants_n; i++) {
                if (strstr(a.area, s_region_variants[i]) != NULL) {
                    area_matches_current = true;
                    break;
                }
            }
            xSemaphoreGive(s_mtx);
        }
        if (!area_matches_current) {
                                    ESP_LOGW(TAG, "    WARN: region mismatch in area");
                                }
                                if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
                                    s_active[found++] = a;
                                    xSemaphoreGive(s_mtx);
                                }
                            }
                        }
                    }
                }
            }
        }
        entry = next;
    }

    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        s_active_n = found;
        xSemaphoreGive(s_mtx);
    }
    /* Diagnostic: total entries in feed */
    int total_count = 0;
    const char *diag_p = s_atom_buf;
    while ((diag_p = strstr(diag_p, "<entry>")) != NULL) { total_count++; diag_p += 7; }

#if 0 // ALERT_INJECT_TEST disabled
    static bool s_test_injected = false;
    if (!s_test_injected && found == 0) {
        alert_client_inject_test();
        s_test_injected = true;
        found = 1;
    }
#endif
    s_ui_dirty = true; /* from poll */
    /* PATCH_V20_ALERT_DIAG: log region being matched */
    {
        char region_copy[64];
        if (s_mtx && xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
            strncpy(region_copy, s_region_ru, sizeof(region_copy) - 1);
            region_copy[sizeof(region_copy) - 1] = 0;
            xSemaphoreGive(s_mtx);
        } else {
            strncpy(region_copy, s_region_ru, sizeof(region_copy) - 1);
            region_copy[sizeof(region_copy) - 1] = 0;
        }
        ESP_LOGI(TAG, "Poll: entries=%d -> active=%d (region='%s')",
                 total_count, found, region_copy);
    }
}

static void alert_task(void *arg) {
    while (time(NULL) < 1735689600) {
        ESP_LOGI(TAG, "waiting for SNTP (time=%ld)", (long)time(NULL));
        /* PATCH_V20_ALERT_SNTP_WAIT: 2s slices so alert_client_request_refresh() is not delayed. */
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(2000));
    }
    ESP_LOGI(TAG, "SNTP synced, starting poll loop");
    while (1) {
        poll_once();
        ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(20 * 60 * 1000));
    }
}

void alert_client_request_refresh(void) {
    if (s_alert_task) xTaskNotifyGive(s_alert_task);
}
void alert_client_init(void) {
    s_mtx = xSemaphoreCreateMutex();
    load_nvs();
    build_region_variants(s_region_ru);  /* PATCH_V21: init variants for default region */
    /* NVS-Р С—Р С‘РЎРѓР В°РЎвЂљР ВµР В»РЎРЉ: РЎРѓРЎвЂљР ВµР С” Р Р† DRAM (Р В±Р ВµР В· MALLOC_CAP_SPIRAM) */
    xTaskCreate(alert_nvs_task, "alert_nvs", 4096, NULL, 4, &s_nvs_task);
    s_atom_buf = heap_caps_malloc(ATOM_BUF_SIZE, MALLOC_CAP_SPIRAM);
    s_cap_buf = heap_caps_malloc(CAP_BUF_SIZE, MALLOC_CAP_SPIRAM);
#if 0 // ALERT_INJECT_TEST disabled
    alert_client_inject_test();
    s_ui_dirty = true;
#endif
    if (s_atom_buf && s_cap_buf) {
        xTaskCreate(alert_task, "alert_task", 8192, NULL, 5, &s_alert_task);
    } else {
        ESP_LOGE(TAG, "PSRAM alloc failed");
    }
}

/* ============================================================
 * Р С›РЎвЂљР Т‘Р ВµР В»РЎРЉР Р…Р В°РЎРЏ Р В·Р В°Р Т‘Р В°РЎвЂЎР В° Р Т‘Р В»РЎРЏ Р В·Р В°Р С—Р С‘РЎРѓР С‘ NVS.
 * Р РЋРЎвЂљР ВµР С” Р Р† DRAM (xTaskCreate Р В±Р ВµР В· MALLOC_CAP_SPIRAM), Р С‘Р Р…Р В°РЎвЂЎР Вµ
 * spi_flash_disable_interrupts_caches_and_other_cpu() РІвЂ вЂ™ assert.
 * ============================================================ */
static void alert_nvs_task(void *arg) {
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        if (s_nvs_dirty) {
            s_nvs_dirty = false;
            save_nvs();
            ESP_LOGI(TAG, "NVS saved (%d read_ids)", s_read_n);
        }
    }
}

void alert_client_inject_test(void) {
    if (!s_mtx) return;
    xSemaphoreTake(s_mtx, portMAX_DELAY);
    if (s_active_n < ALERT_MAX_ACTIVE) {
        alert_t *a = &s_active[s_active_n++];
        memset(a, 0, sizeof(*a));
        strncpy(a->id, "TEST-INJECT", ALERT_ID_LEN - 1);
        strncpy(a->event, "TEST EVENT", ALERT_EVENT_LEN - 1);
        strncpy(a->area, "TEST AREA", ALERT_AREA_LEN - 1);
        strncpy(a->description, "TEST DESCRIPTION", ALERT_DESC_LEN - 1);
        a->severity = 2;
        a->effective = time(NULL);
        a->expires = time(NULL) + 3600;
        a->is_read = false;
    }
    xSemaphoreGive(s_mtx);
    s_ui_dirty = true; /* from inject */
    ESP_LOGI(TAG, "TEST alert injected (active=%d)", s_active_n);
}

int alert_client_get_snapshot(alert_t *out, int max) {
    if (!s_mtx) return 0;

    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        int n = s_active_n < max ? s_active_n : max;
        memcpy(out, s_active, n * sizeof(alert_t));
        xSemaphoreGive(s_mtx);
        return n;
    }
    return 0;
}

void alert_client_mark_all_read(void) {
    if (!s_mtx) return;
    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        for (int i = 0; i < s_active_n; i++) {
            add_read_mem(s_active[i].id);
            s_active[i].is_read = true;
        }
        xSemaphoreGive(s_mtx);
    }
    /* NVS write Р Р† Р С•РЎвЂљР Т‘Р ВµР В»РЎРЉР Р…Р С•Р в„– Р В·Р В°Р Т‘Р В°РЎвЂЎР Вµ (LVGL stack Р Р† PSRAM РІР‚вЂќ Р Р…Р ВµР В»РЎРЉР В·РЎРЏ) */
    s_nvs_dirty = true;
    s_ui_dirty = true;
    if (s_nvs_task) xTaskNotifyGive(s_nvs_task);
}

bool alert_client_has_unread(void) {
    if (!s_mtx) return false;

    bool res = false;
    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        for (int i = 0; i < s_active_n; i++) {
            if (!s_active[i].is_read) { res = true; break; }
        }
        xSemaphoreGive(s_mtx);
    }
    return res;
}

uint8_t alert_client_max_severity(void) {
    if (!s_mtx) return 0;

    uint8_t mx = 0;
    if (xSemaphoreTake(s_mtx, portMAX_DELAY) == pdTRUE) {
        for (int i = 0; i < s_active_n; i++) {
            if (s_active[i].severity > mx) mx = s_active[i].severity;
        }
        xSemaphoreGive(s_mtx);
    }
    return mx;
}

bool alert_client_consume_ui_dirty(void) {
    if (s_ui_dirty) { s_ui_dirty = false; return true; }
    return false;
}
