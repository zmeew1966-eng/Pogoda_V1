#include "audio_player.h"
#include "esp_log.h"
#include "esp_timer.h"
#include "esp_heap_caps.h"
#include "esp_http_client.h"
#include "esp_audio_simple_dec.h"
#include "esp_audio_simple_dec_default.h"
#include "esp_crt_bundle.h"
#include "esp_ae_eq.h"
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/stream_buffer.h"
#include "freertos/semphr.h"
#include "driver/i2s_std.h"
#include "mp3dec.h"
#include "nvs_flash.h"
#include "esp_task_wdt.h"
#include "nvs.h"
#include <string.h>
#include <stdlib.h>

static const char *TAG = "AUDIO";

#define I2S_PORT            I2S_NUM_0
#define I2S_SAMPLE_RATE     44100
#define HTTP_BUF_SIZE       (16 * 1024)
#define PCM_BUF_SIZE        (16384)
#define STREAM_BUF_SIZE     (128 * 1024)
#define COMPRESSED_BUF_SIZE (512 * 1024)
#define AAC_INPUT_SIZE      (16384)
#define AAC_PCM_SIZE        (32768)
#define HIGH_WATERMARK     (64 * 1024)
#define LOW_WATERMARK      (32 * 1024)
#define AUDIO_STALL_TIMEOUT_US  15000000LL  /* 15 s without decoded frame -> error */

static i2s_chan_handle_t s_tx_handle = NULL;
static volatile bool s_is_playing = false;
static int s_volume = 50;
static bool s_volume_loaded = false;
static TaskHandle_t s_nvs_save_task = NULL;
static StreamBufferHandle_t s_compressed_buf = NULL;
static TaskHandle_t s_net_task_handle = NULL;
static TaskHandle_t s_play_task_handle = NULL;

/* Race-safe play/stop coordination.
 * Root cause of "xStreamBufferReceive assert": play() re-created tasks
 * before the previous play_task had exited its xStreamBufferReceive,
 * so two tasks waited on the same stream buffer -> FreeRTOS assert.
 * Solution: generation counter + atomic active-task counters + mutex. */
typedef struct {
    char *url;
    uint32_t gen;
} play_ctx_t;

static SemaphoreHandle_t s_audio_mtx = NULL;
static volatile uint32_t s_play_gen = 0;
static volatile int s_active_play = 0;
static volatile int s_active_net  = 0;

/* === Event notification (set from UI, called from audio tasks) === */
static volatile audio_player_event_cb_t s_event_cb = NULL;
static volatile audio_player_codec_t    s_current_codec = AUDIO_CODEC_NONE;
static volatile bool                    s_error_notified = false;

static void notify_event(audio_player_event_t evt, const char *reason)
{
    audio_player_event_cb_t cb = s_event_cb;
    if (cb) cb(evt, reason);
}

/* Idempotent per-generation error notifier.
   Safe to call from network_task / play_task / aac_play_task:
   if the generation has already advanced (user stop, new play, or a
   concurrent error), this is a no-op. */
static void notify_error(uint32_t my_gen, const char *reason)
{
    if (s_play_gen != my_gen) return;
    if (s_error_notified)     return;
    s_error_notified = true;
    s_is_playing = false;
    s_play_gen++;
    ESP_LOGE(TAG, "Stream error (gen=%u): %s", (unsigned)my_gen, reason ? reason : "?");
    notify_event(AUDIO_PLAYER_EVT_ERROR, reason);
}

void audio_player_set_event_cb(audio_player_event_cb_t cb) { s_event_cb = cb; }
audio_player_codec_t audio_player_get_codec(void) { return (audio_player_codec_t)s_current_codec; }

/* Forward decl: is_aac_stream() is defined further below (after EQ block). */
static bool is_aac_stream(const char *url, const char *content_type);

audio_player_codec_t audio_player_url_codec(const char *url) {
    return is_aac_stream(url, NULL) ? AUDIO_CODEC_AAC : AUDIO_CODEC_MP3;
}

/* === 5-band EQ state === */
#define EQ_BANDS 5
static const uint32_t EQ_FC[EQ_BANDS] = {100, 400, 1000, 3000, 8000};
static const float    EQ_Q            = 1.0f;
static esp_ae_eq_handle_t s_eq       = NULL;
static SemaphoreHandle_t  s_eq_mtx   = NULL;
static int                s_eq_rate  = 0;
static float              s_eq_gains[EQ_BANDS] = {0, 0, 0, 0, 0};
static volatile bool      s_eq_dirty[EQ_BANDS] = {false, false, false, false, false};

/* WDT-safe counters for diagnostics */
static volatile uint32_t  s_mp3_frames = 0;
static volatile uint32_t  s_aac_frames = 0;

/* ������� ������ ��� ���������� ��������� (���� � Internal RAM) */
static void nvs_save_worker(void *arg) {
    (void)arg;
    while (1) {
        ulTaskNotifyTake(pdTRUE, portMAX_DELAY);
        /* Debounce: drain notifications within 300 ms so slider drag
           results in one NVS write instead of ~12/s. */
        while (ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(300)) > 0) { /* drain */ }
        nvs_handle_t h;
        if (nvs_open("storage", NVS_READWRITE, &h) == ESP_OK) {
            nvs_set_i32(h, "radio_vol", s_volume);
            int8_t g0 = (int8_t)(s_eq_gains[0] * 10.0f + (s_eq_gains[0] >= 0.0f ? 0.5f : -0.5f));
            int8_t g1 = (int8_t)(s_eq_gains[1] * 10.0f + (s_eq_gains[1] >= 0.0f ? 0.5f : -0.5f));
            int8_t g2 = (int8_t)(s_eq_gains[2] * 10.0f + (s_eq_gains[2] >= 0.0f ? 0.5f : -0.5f));
            int8_t g3 = (int8_t)(s_eq_gains[3] * 10.0f + (s_eq_gains[3] >= 0.0f ? 0.5f : -0.5f));
            int8_t g4 = (int8_t)(s_eq_gains[4] * 10.0f + (s_eq_gains[4] >= 0.0f ? 0.5f : -0.5f));
            nvs_set_i8(h, "eq_b0", g0);
            nvs_set_i8(h, "eq_b1", g1);
            nvs_set_i8(h, "eq_b2", g2);
            nvs_set_i8(h, "eq_b3", g3);
            nvs_set_i8(h, "eq_b4", g4);
            nvs_commit(h);
            nvs_close(h);
            ESP_LOGI(TAG, "Saved: vol=%d%% eq=%d/%d/%d/%d/%d (x10 dB)",
                     s_volume, g0, g1, g2, g3, g4);
        }
    }
}

static bool is_aac_stream(const char *url, const char *content_type) {
    /* Content-Type ������������ (���� ����) */
    if (content_type && content_type[0]) {
        if (strstr(content_type, "aac")) return true;
        if (strstr(content_type, "mp4a")) return true;
        if (strstr(content_type, "audio/mpeg")) return false;
        if (strstr(content_type, "audio/mp3")) return false;
    }
    /* Fallback �� URL: ����� ��������� "aac" (��� ����� ��������) */
    if (url) {
        for (const char *p = url; *p; p++) {
            if ((p[0] == 'a' || p[0] == 'A') &&
                (p[1] == 'a' || p[1] == 'A') &&
                (p[2] == 'c' || p[2] == 'C')) {
                /* ����������: .mp3, mp3-, mp3 � URL � ����� �� AAC */
                return true;
            }
        }
        if (strstr(url, ".m4a") || strstr(url, ".m4b") || strstr(url, ".mp4")) return true;
    }
    return false;
}

static void network_task(void *arg) {
    play_ctx_t *ctx = (play_ctx_t *)arg;
    char *url = ctx->url;
    uint32_t my_gen = ctx->gen;
    free(ctx);
    ESP_LOGI(TAG, "Network task started (gen=%u)", (unsigned)my_gen);

    esp_http_client_config_t cfg = {
        .url = url,
        .crt_bundle_attach = esp_crt_bundle_attach,
        .timeout_ms = 10000,
        .buffer_size = HTTP_BUF_SIZE,
        .disable_auto_redirect = false,
    };
    esp_http_client_handle_t client = esp_http_client_init(&cfg);
    if (!client) {
        free(url);
        notify_error(my_gen, "HTTP init failed");
        __atomic_sub_fetch(&s_active_net, 1, __ATOMIC_SEQ_CST);
        vTaskDelete(NULL); return;
    }

    esp_http_client_set_header(client, "User-Agent", "VLC/3.0.9");
    esp_http_client_set_header(client, "Icy-MetaData", "0");

    if (esp_http_client_open(client, 0) != ESP_OK) {
        ESP_LOGE(TAG, "HTTP open failed");
        esp_http_client_cleanup(client);
        free(url);
        notify_error(my_gen, "Connect fail");
        __atomic_sub_fetch(&s_active_net, 1, __ATOMIC_SEQ_CST);
        vTaskDelete(NULL); return;
    }
    esp_http_client_fetch_headers(client);

    char *ct_debug = NULL;
    esp_http_client_get_header(client, "Content-Type", &ct_debug);
    ESP_LOGI(TAG, "Stream open, CT=%s, feeding buffer", ct_debug ? ct_debug : "?");

    uint8_t *buf = heap_caps_malloc(HTTP_BUF_SIZE, MALLOC_CAP_SPIRAM);
    uint32_t total_read = 0;
    bool     got_any = false;
    int64_t t_start = esp_timer_get_time();
    while (s_is_playing && s_play_gen == my_gen) {
        int read = esp_http_client_read(client, (char *)buf, HTTP_BUF_SIZE);
        if (read > 0) { total_read += read; got_any = true; }
        int64_t t_now = esp_timer_get_time();
        if (t_now - t_start > 5000000) {
            ESP_LOGI(TAG, "net rate: %.1f KB/s total=%u KB",
                     (total_read / 1024.0) * 1000000.0 / (t_now - t_start),
                     (unsigned)(total_read / 1024));
            t_start = t_now;
            total_read = 0;
        }
        if (read <= 0) {
            ESP_LOGW(TAG, "HTTP read EOF/timeout");
            break;
        }
        StreamBufferHandle_t sb = s_compressed_buf;
        if (!sb) break;
        /* ���������� ��� ����������� �����; ����� MP3/AAC ����� ����� > ��� */
        size_t sent = 0;
        while (sent < (size_t)read && s_is_playing && s_play_gen == my_gen) {
            size_t chunk = xStreamBufferSend(sb, buf + sent, read - sent, pdMS_TO_TICKS(50));
            if (chunk == 0) break;
            sent += chunk;
        }
        if (sent < (size_t)read) {
            ESP_LOGW(TAG, "stream buffer full, dropped %d bytes", (int)(read - sent));
        }
    }

    free(buf);
    esp_http_client_close(client);
    esp_http_client_cleanup(client);
    free(url);
    ESP_LOGI(TAG, "Network task stopped (gen=%u)", (unsigned)my_gen);
    /* If gen still ours: stream died (live radio never EOFs naturally).
       If gen already moved: user stop / new play - stay silent. */
    if (s_play_gen == my_gen) {
        notify_error(my_gen, got_any ? "Stream lost" : "No data");
    }
    __atomic_sub_fetch(&s_active_net, 1, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

/* === EQ helpers (call with s_eq_mtx held for _locked variants) === */
static void eq_close_locked(void)
{
    if (s_eq) { esp_ae_eq_close(s_eq); s_eq = NULL; }
    s_eq_rate = 0;
}

static esp_err_t eq_open_locked(int rate, int ch)
{
    eq_close_locked();
    for (int i = 0; i < EQ_BANDS; i++) s_eq_dirty[i] = false;
    esp_ae_eq_filter_para_t para[EQ_BANDS];
    for (int i = 0; i < EQ_BANDS; i++) {
        para[i].filter_type = ESP_AE_EQ_FILTER_PEAK;
        para[i].fc          = EQ_FC[i];
        para[i].q           = EQ_Q;
        para[i].gain        = s_eq_gains[i];
    }
    esp_ae_eq_cfg_t cfg = {
        .sample_rate     = (uint32_t)rate,
        .channel         = (uint8_t)ch,
        .bits_per_sample = 16,
        .filter_num      = EQ_BANDS,
        .para            = para,
    };
    esp_ae_err_t err = esp_ae_eq_open(&cfg, &s_eq);
    if (err != ESP_AE_ERR_OK) {
        ESP_LOGE(TAG, "EQ open failed %d (rate=%d ch=%d)", err, rate, ch);
        s_eq = NULL;
        return ESP_FAIL;
    }
    s_eq_rate = rate;
    ESP_LOGI(TAG, "EQ opened: %d Hz, %d ch, %d bands", rate, ch, EQ_BANDS);
    return ESP_OK;
}

static void eq_reconfig(int rate, int ch)
{
    if (!s_eq_mtx) return;
    xSemaphoreTake(s_eq_mtx, portMAX_DELAY);
    if (s_eq && rate == s_eq_rate) {
        /* same rate: preserve filter states, just reset internal biquad state */
        esp_ae_eq_reset(s_eq);
        ESP_LOGI(TAG, "EQ reset (rate unchanged %d Hz)", rate);
    } else {
        eq_open_locked(rate, ch);
    }
    xSemaphoreGive(s_eq_mtx);
}

/* Apply any gains changed via audio_player_set_eq_band().
   Call with s_eq_mtx held. No-op if no changes or EQ not open. */
static void eq_apply_pending_locked(void)
{
    bool any = false;
    for (int i = 0; i < EQ_BANDS; i++) if (s_eq_dirty[i]) { any = true; break; }
    if (!any) return;
    if (!s_eq) {
        for (int i = 0; i < EQ_BANDS; i++) s_eq_dirty[i] = false;
        return;
    }
    for (int i = 0; i < EQ_BANDS; i++) {
        if (!s_eq_dirty[i]) continue;
        esp_ae_eq_filter_para_t para = {0};
        if (esp_ae_eq_get_filter_para(s_eq, (uint8_t)i, &para) == ESP_AE_ERR_OK) {
            para.gain = s_eq_gains[i];
            if (esp_ae_eq_set_filter_para(s_eq, (uint8_t)i, &para) == ESP_AE_ERR_OK) {
                ESP_LOGI(TAG, "EQ band %d -> %.1f dB (applied)", i, s_eq_gains[i]);
            } else {
                ESP_LOGW(TAG, "EQ band %d set para failed", i);
            }
        }
        s_eq_dirty[i] = false;
    }
}

static void eq_process_locked(void *buf, uint32_t sample_num)
{
    if (!s_eq || !buf || sample_num == 0) return;
    esp_ae_err_t err = esp_ae_eq_process(s_eq, sample_num, buf, buf);
    if (err != ESP_AE_ERR_OK) {
        static int fail_cnt = 0;
        if (fail_cnt < 5) ESP_LOGW(TAG, "EQ process err %d (n=%u)", err, (unsigned)sample_num);
        fail_cnt++;
    }
}

static void play_task(void *arg) {
    uint32_t my_gen = (uint32_t)(intptr_t)arg;
    ESP_LOGI(TAG, "Play task started (gen=%u)", (unsigned)my_gen);

    HMP3Decoder decoder = MP3InitDecoder();
    uint8_t *stream_buf = heap_caps_malloc(STREAM_BUF_SIZE, MALLOC_CAP_SPIRAM);
    short *pcm_frame = heap_caps_malloc(PCM_BUF_SIZE, MALLOC_CAP_SPIRAM);
    int bytes_in_stream_buf = 0;
    bool i2s_configured = false;
    bool is_buffering = true;
    int consecutive_errors = 0;
    int64_t t_last_ok = esp_timer_get_time();
    bool    reported_playing = false;

    while (s_is_playing && s_play_gen == my_gen) {
        /* Stall watchdog: no decoded frame for 15 s -> stream error. */
        if ((esp_timer_get_time() - t_last_ok) > AUDIO_STALL_TIMEOUT_US) {
            notify_error(my_gen, "No audio data");
            break;
        }

        if (!s_compressed_buf) {
            vTaskDelay(pdMS_TO_TICKS(50));
            continue;
        }

        /* WDT-safe: diagnostic + yield to idle */
        if (++s_mp3_frames % 200 == 0) {
            ESP_LOGI(TAG, "MP3 alive: %u frames, buf=%d, gen=%u",
                     (unsigned)s_mp3_frames, bytes_in_stream_buf, (unsigned)my_gen);
        }
        /* esp_task_wdt_reset(); -- not in TWDT, no-op, spams log */

        if (is_buffering) {
            size_t got = xStreamBufferReceive(
                s_compressed_buf,
                stream_buf + bytes_in_stream_buf,
                STREAM_BUF_SIZE - bytes_in_stream_buf,
                pdMS_TO_TICKS(100)
            );
            if (got > 0) bytes_in_stream_buf += got;
            if (bytes_in_stream_buf >= HIGH_WATERMARK) {
                is_buffering = false;
                ESP_LOGI(TAG, "Buffer filled (%d bytes), starting playback", bytes_in_stream_buf);
            }
            continue;
        }

        if (bytes_in_stream_buf < STREAM_BUF_SIZE) {
            size_t got = xStreamBufferReceive(
                s_compressed_buf,
                stream_buf + bytes_in_stream_buf,
                STREAM_BUF_SIZE - bytes_in_stream_buf,
                pdMS_TO_TICKS(10)
            );
            if (got > 0) bytes_in_stream_buf += got;
        }

        unsigned char *read_ptr = stream_buf;
        int bytes_left = bytes_in_stream_buf;

        while (bytes_left > 0) {
            int offset = MP3FindSyncWord(read_ptr, bytes_left);
            if (offset < 0) break;

            read_ptr += offset;
            bytes_left -= offset;

            int err = MP3Decode(decoder, &read_ptr, &bytes_left, pcm_frame, 0);
            if (err == 0) {
                MP3FrameInfo info;
                MP3GetLastFrameInfo(decoder, &info);
                consecutive_errors = 0;
                t_last_ok = esp_timer_get_time();
                if (!reported_playing) {
                    reported_playing = true;
                    notify_event(AUDIO_PLAYER_EVT_PLAYING, NULL);
                }

                if (!i2s_configured && s_tx_handle) {
                    int sr = info.samprate;
                    // ������ �� ������������ ������ (0, �������������, �����)
                    if (sr < 8000 || sr > 48000) {
                        ESP_LOGW(TAG, "Invalid sample rate %d, falling back to 44100", sr);
                        sr = 44100;
                    }
                    i2s_channel_disable(s_tx_handle);
                    i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(sr);
                    i2s_channel_reconfig_std_clock(s_tx_handle, &clk);
                    i2s_channel_enable(s_tx_handle);
                    i2s_configured = true;
                    ESP_LOGI(TAG, "I2S reconf: %d Hz, %d ch", sr, info.nChans);
                    eq_reconfig(sr, 2);  /* I2S slot is always stereo */
                }

                int samples = info.outputSamps;
                if (info.nChans == 1) {
                    for (int i = samples - 1; i >= 0; i--) {
                        pcm_frame[i*2]     = pcm_frame[i];
                        pcm_frame[i*2 + 1] = pcm_frame[i];
                    }
                    samples *= 2;
                }

                int vm = (s_volume * 256) / 100;
                for (int i = 0; i < samples; i++) {
                    int32_t s = pcm_frame[i];
                    s = (s * vm) >> 8;
                    if (s > 32767) s = 32767;
                    if (s < -32768) s = -32768;
                    pcm_frame[i] = (int16_t)s;
                }

                int max_samples = PCM_BUF_SIZE / 2;
                if (samples > max_samples) {
                    ESP_LOGW(TAG, "samples %d > max %d, clamping", samples, max_samples);
                    samples = max_samples;
                }
                if (s_tx_handle) {
                    if (s_eq_mtx) xSemaphoreTake(s_eq_mtx, portMAX_DELAY);
                    eq_apply_pending_locked();
                    eq_process_locked(pcm_frame, (uint32_t)samples / 2);
                    if (s_eq_mtx) xSemaphoreGive(s_eq_mtx);

                    size_t written = 0;
                    i2s_channel_write(s_tx_handle, pcm_frame, samples * 2, &written, portMAX_DELAY);
                }
                /* pacing ������ ��� i2s_channel_write(portMAX_DELAY) � DMA ������ ���� */
                break;
            } else if (err == ERR_MP3_INDATA_UNDERFLOW) {
                break;
            } else {
                /* Skip ~1 MP3 frame (300B) ������ 1 �����; ����� 10 ������ � ����� */
                int skip = (bytes_left > 300) ? 300 : bytes_left;
                read_ptr += skip;
                bytes_left -= skip;
                consecutive_errors++;
                if (consecutive_errors > 10) {
                    ESP_LOGW(TAG, "MP3 too many errors (%d), discarding rest", consecutive_errors);
                    bytes_left = 0;
                    consecutive_errors = 0;
                }
            }
        }

        if (bytes_left > 0 && read_ptr != stream_buf) {
            memmove(stream_buf, read_ptr, bytes_left);
            bytes_in_stream_buf = bytes_left;
        } else if (bytes_left == 0) {
            bytes_in_stream_buf = 0;
        }

        if (bytes_in_stream_buf < LOW_WATERMARK) {
            is_buffering = true;
            ESP_LOGW(TAG, "Buffer low (%d bytes), pausing playback", bytes_in_stream_buf);
        }
    }

    MP3FreeDecoder(decoder);
    free(stream_buf);
    free(pcm_frame);
    ESP_LOGI(TAG, "Play task stopped (gen=%u)", (unsigned)my_gen);
    __atomic_sub_fetch(&s_active_play, 1, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

void audio_player_load_volume(void) {
    if (s_volume_loaded) return;
    nvs_handle_t h;
    if (nvs_open("storage", NVS_READONLY, &h) == ESP_OK) {
        int32_t v = 50;
        nvs_get_i32(h, "radio_vol", &v);
        if (v < 0) v = 0;
        if (v > 100) v = 100;
        s_volume = v;
        /* Restore persisted 5-band EQ gains (int8, tenths of dB).
           Clamp to [-12,+12] in case NVS has stale out-of-range values. */
        int8_t g;
        if (nvs_get_i8(h, "eq_b0", &g) == ESP_OK) { float f = g / 10.0f; if (f >= -12.0f && f <= 12.0f) s_eq_gains[0] = f; }
        if (nvs_get_i8(h, "eq_b1", &g) == ESP_OK) { float f = g / 10.0f; if (f >= -12.0f && f <= 12.0f) s_eq_gains[1] = f; }
        if (nvs_get_i8(h, "eq_b2", &g) == ESP_OK) { float f = g / 10.0f; if (f >= -12.0f && f <= 12.0f) s_eq_gains[2] = f; }
        if (nvs_get_i8(h, "eq_b3", &g) == ESP_OK) { float f = g / 10.0f; if (f >= -12.0f && f <= 12.0f) s_eq_gains[3] = f; }
        if (nvs_get_i8(h, "eq_b4", &g) == ESP_OK) { float f = g / 10.0f; if (f >= -12.0f && f <= 12.0f) s_eq_gains[4] = f; }
        nvs_close(h);
        ESP_LOGI(TAG, "Loaded: vol=%d%% eq=%.1f/%.1f/%.1f/%.1f/%.1f dB",
                 s_volume, s_eq_gains[0], s_eq_gains[1], s_eq_gains[2],
                 s_eq_gains[3], s_eq_gains[4]);
    }
    s_volume_loaded = true;
    if (!s_nvs_save_task) {
        xTaskCreate(nvs_save_worker, "aud_nvs", 3072, NULL, 5, &s_nvs_save_task);
    }
}
esp_err_t audio_player_init(int bclk_pin, int ws_pin, int dout_pin) {
    if (!s_audio_mtx) {
        s_audio_mtx = xSemaphoreCreateMutex();
        if (!s_audio_mtx) {
            ESP_LOGE(TAG, "mutex create failed");
            return ESP_ERR_NO_MEM;
        }
    }
    if (!s_eq_mtx) {
        s_eq_mtx = xSemaphoreCreateMutex();
        if (!s_eq_mtx) {
            ESP_LOGE(TAG, "eq mutex create failed");
            return ESP_ERR_NO_MEM;
        }
    }

    i2s_chan_config_t chan_cfg = I2S_CHANNEL_DEFAULT_CONFIG(I2S_PORT, I2S_ROLE_MASTER);
    chan_cfg.dma_desc_num = 12;
    chan_cfg.dma_frame_num = 480;
    chan_cfg.auto_clear_after_cb = true;

    esp_err_t err = i2s_new_channel(&chan_cfg, &s_tx_handle, NULL);
    if (err != ESP_OK) return err;

    i2s_std_config_t std_cfg = {
        .clk_cfg  = I2S_STD_CLK_DEFAULT_CONFIG(I2S_SAMPLE_RATE),
        .slot_cfg = I2S_STD_PHILIPS_SLOT_DEFAULT_CONFIG(I2S_DATA_BIT_WIDTH_16BIT, I2S_SLOT_MODE_STEREO),
        .gpio_cfg = { .mclk = I2S_GPIO_UNUSED, .bclk = bclk_pin, .ws = ws_pin, .dout = dout_pin, .din = I2S_GPIO_UNUSED },
    };

    err = i2s_channel_init_std_mode(s_tx_handle, &std_cfg);
    if (err != ESP_OK) return err;

    err = i2s_channel_enable(s_tx_handle);
    if (err != ESP_OK) return err;

    ESP_LOGI(TAG, "I2S initialized");
    return ESP_OK;
}

static void aac_play_task(void *arg) {
    uint32_t my_gen = (uint32_t)(intptr_t)arg;
    ESP_LOGI(TAG, "AAC Play task started (gen=%u)", (unsigned)my_gen);

    esp_audio_dec_register_default();
    esp_audio_simple_dec_register_default();

    esp_audio_simple_dec_cfg_t dec_cfg = {0};
    dec_cfg.dec_type = ESP_AUDIO_SIMPLE_DEC_TYPE_AAC;
    dec_cfg.use_frame_dec = false;

    esp_audio_simple_dec_handle_t dec = NULL;
    esp_audio_err_t err = esp_audio_simple_dec_open(&dec_cfg, &dec);
    if (err != ESP_AUDIO_ERR_OK || !dec) {
        ESP_LOGE(TAG, "AAC open failed 0x%x", err);
        notify_error(my_gen, "AAC init failed");
        __atomic_sub_fetch(&s_active_play, 1, __ATOMIC_SEQ_CST);
        vTaskDelete(NULL);
        return;
    }

    uint8_t *stream_buf = heap_caps_malloc(AAC_INPUT_SIZE, MALLOC_CAP_SPIRAM);
    uint8_t *pcm_buf = heap_caps_malloc(AAC_PCM_SIZE, MALLOC_CAP_SPIRAM);
    if (!stream_buf || !pcm_buf) {
        ESP_LOGE(TAG, "AAC OOM");
        esp_audio_simple_dec_close(dec);
        free(stream_buf); free(pcm_buf);
        notify_error(my_gen, "AAC OOM");
        __atomic_sub_fetch(&s_active_play, 1, __ATOMIC_SEQ_CST);
        vTaskDelete(NULL);
        return;
    }

    int bytes_in_buf = 0;
    bool i2s_configured = false;
    uint32_t decoded_frames = 0;
    int idle_loops = 0;
    int64_t t_last_ok = esp_timer_get_time();
    bool    reported_playing = false;

    while (s_is_playing && s_play_gen == my_gen) {
        /* Stall watchdog: no decoded frame for 15 s -> stream error. */
        if ((esp_timer_get_time() - t_last_ok) > AUDIO_STALL_TIMEOUT_US) {
            notify_error(my_gen, "No audio data");
            break;
        }

        if (!s_compressed_buf) {
            vTaskDelay(pdMS_TO_TICKS(10));
            continue;
        }

        /* WDT-safe: diagnostic every ~250 frames (roughly 5 s) + feed WDT */
        if (++s_aac_frames % 250 == 0) {
            ESP_LOGI(TAG, "AAC alive: %u frames, in_buf=%d, gen=%u",
                     (unsigned)s_aac_frames, bytes_in_buf, (unsigned)my_gen);
        }
        /* esp_task_wdt_reset(); -- not in TWDT, no-op, spams log */

        /* ������ �������� ����������� ����� */
        if (bytes_in_buf < AAC_INPUT_SIZE) {
            size_t got = xStreamBufferReceive(
                s_compressed_buf,
                stream_buf + bytes_in_buf,
                AAC_INPUT_SIZE - bytes_in_buf,
                pdMS_TO_TICKS(10)
            );
            if (got > 0) {
                bytes_in_buf += got;
                idle_loops = 0;
            }
        }

        /* ������ ������������ � ��� ������ */
        if (bytes_in_buf < 128) {
            static int diag_tick = 0;
            if ((diag_tick++ % 250) == 0) {
                ESP_LOGI(TAG, "AAC diag: in_buf=%d stream_avail=%u",
                         bytes_in_buf,
                         (unsigned)xStreamBufferBytesAvailable(s_compressed_buf));
            }
            
            if (++idle_loops > 1800) {  /* ~5 s ��� ������ */
                ESP_LOGW(TAG, "AAC no data for 90s, stopping");
                break;
            }
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

        esp_audio_simple_dec_raw_t raw = {0};
        raw.buffer = stream_buf;
        raw.len = bytes_in_buf;
        raw.consumed = 0;
        raw.eos = false;
        raw.frame_recover = ESP_AUDIO_SIMPLE_DEC_RECOVERY_NONE;

        esp_audio_simple_dec_out_t out = {0};
        out.buffer = pcm_buf;
        out.len = AAC_PCM_SIZE;
        out.decoded_size = 0;

        err = esp_audio_simple_dec_process(dec, &raw, &out);

        int consumed = raw.consumed;
        if (consumed > 0 && consumed <= bytes_in_buf) {
            memmove(stream_buf, stream_buf + consumed, bytes_in_buf - consumed);
            bytes_in_buf -= consumed;
        }

        if (err == ESP_AUDIO_ERR_BUFF_NOT_ENOUGH) {
            ESP_LOGW(TAG, "AAC pcm needs %u (have %d)", out.needed_size, AAC_PCM_SIZE);
            continue;
        }

        if (err == ESP_AUDIO_ERR_OK && out.decoded_size > 0) {
            /* Defensive: decoder can occasionally report corrupt size after
               consecutive decode errors. Clamp to PCM buffer to avoid
               OOB read in esp_ae_eq_process / i2s_channel_write. */
            if (out.decoded_size > (uint32_t)AAC_PCM_SIZE) {
                ESP_LOGE(TAG, "AAC decoded_size %u > buf %d, skipping frame",
                         (unsigned)out.decoded_size, (int)AAC_PCM_SIZE);
                out.decoded_size = 0;
                err = ESP_AUDIO_ERR_FAIL;
            } else {
            decoded_frames++;
            t_last_ok = esp_timer_get_time();
            if (!reported_playing) {
                reported_playing = true;
                notify_event(AUDIO_PLAYER_EVT_PLAYING, NULL);
            }

            if (!i2s_configured && s_tx_handle) {
                esp_audio_simple_dec_info_t info = {0};
                esp_audio_simple_dec_get_info(dec, &info);
                if (info.sample_rate >= 8000) {
                    i2s_channel_disable(s_tx_handle);
                    i2s_std_clk_config_t clk = I2S_STD_CLK_DEFAULT_CONFIG(info.sample_rate);
                    i2s_channel_reconfig_std_clock(s_tx_handle, &clk);
                    i2s_channel_enable(s_tx_handle);
                    i2s_configured = true;
                    ESP_LOGI(TAG, "AAC I2S reconf: %u Hz, %u ch", info.sample_rate, info.channel);
                    eq_reconfig((int)info.sample_rate, 2);  /* I2S slot is stereo */
                }
            }

            if (s_tx_handle && i2s_configured) {
                int16_t *samples = (int16_t *)pcm_buf;
                int count = out.decoded_size / 2;
                int vm = (s_volume * 256) / 100;
                for (int i = 0; i < count; i++) {
                    int32_t s = samples[i];
                    s = (s * vm) >> 8;
                    if (s > 32767) s = 32767;
                    if (s < -32768) s = -32768;
                    samples[i] = (int16_t)s;
                }
                /* FIX: was double-processing EQ on the same buffer (bug).
                   Now matches MP3 path: apply pending then process ONCE. */
                if (s_eq_mtx) xSemaphoreTake(s_eq_mtx, portMAX_DELAY);
                eq_apply_pending_locked();
                eq_process_locked(pcm_buf, (uint32_t)(out.decoded_size / 4));
                if (s_eq_mtx) xSemaphoreGive(s_eq_mtx);

                size_t written = 0;
                i2s_channel_write(s_tx_handle, pcm_buf, out.decoded_size, &written, portMAX_DELAY);
            }
            }  /* else (clamp ok) */
        } else if (err != ESP_AUDIO_ERR_OK) {
            ESP_LOGD(TAG, "AAC decode err 0x%x (consumed %d)", err, consumed);
            /* ����� ����� � ��������� yield, ����� �� ����������� */
            vTaskDelay(pdMS_TO_TICKS(5));
        }
    }

    ESP_LOGI(TAG, "AAC Play task stopped (frames=%u, gen=%u)", decoded_frames, (unsigned)my_gen);
    esp_audio_simple_dec_close(dec);
    free(stream_buf);
    free(pcm_buf);
    __atomic_sub_fetch(&s_active_play, 1, __ATOMIC_SEQ_CST);
    vTaskDelete(NULL);
}

esp_err_t audio_player_play(const char *url) {
    if (!s_audio_mtx) return ESP_ERR_INVALID_STATE;
    if (xSemaphoreTake(s_audio_mtx, portMAX_DELAY) != pdTRUE) return ESP_ERR_INVALID_STATE;

    /* Signal old tasks to exit (they check s_play_gen == my_gen) */
    s_is_playing = false;
    s_play_gen++;

    /* Wait for old tasks to actually exit.
       We hold the mutex � tasks do NOT take it on exit (they only use atomics),
       so no deadlock. Polling with short delays. */
    int waited = 0;
    while ((__atomic_load_n(&s_active_play, __ATOMIC_SEQ_CST) ||
            __atomic_load_n(&s_active_net,  __ATOMIC_SEQ_CST)) && waited < 3000) {
        vTaskDelay(pdMS_TO_TICKS(20));
        waited += 20;
    }
    if (__atomic_load_n(&s_active_play, __ATOMIC_SEQ_CST) ||
        __atomic_load_n(&s_active_net,  __ATOMIC_SEQ_CST)) {
        ESP_LOGE(TAG, "Old tasks stuck after %d ms, aborting play", waited);
        xSemaphoreGive(s_audio_mtx);
        return ESP_ERR_INVALID_STATE;
    }

    /* Reuse stream buffer (never freed to avoid dangling pointer) */
    if (!s_compressed_buf) {
        s_compressed_buf = xStreamBufferCreateWithCaps(COMPRESSED_BUF_SIZE, 1, MALLOC_CAP_SPIRAM);
        if (!s_compressed_buf) {
            ESP_LOGE(TAG, "Failed to create buffer");
            xSemaphoreGive(s_audio_mtx);
            return ESP_ERR_NO_MEM;
        }
    } else {
        uint8_t tmp[128];
        while (xStreamBufferReceive(s_compressed_buf, tmp, sizeof(tmp), 0) > 0) {}
    }

    s_is_playing = true;
    s_error_notified = false;
    uint32_t my_gen = ++s_play_gen;

    char *url_copy = strdup(url);
    play_ctx_t *net_ctx = (play_ctx_t *)malloc(sizeof(play_ctx_t));
    if (!url_copy || !net_ctx) {
        ESP_LOGE(TAG, "OOM for play ctx");
        free(url_copy);
        free(net_ctx);
        s_is_playing = false;
        xSemaphoreGive(s_audio_mtx);
        return ESP_ERR_NO_MEM;
    }
    net_ctx->url = url_copy;
    net_ctx->gen = my_gen;

    bool is_aac = is_aac_stream(url, NULL);
    s_current_codec = is_aac ? AUDIO_CODEC_AAC : AUDIO_CODEC_MP3;
    TaskFunction_t pfunc = is_aac ? aac_play_task : play_task;
    ESP_LOGI(TAG, "Task: %s gen=%u heap: internal=%u PSRAM=%u",
             (pfunc == aac_play_task) ? "AAC" : "MP3", (unsigned)my_gen,
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));

    /* net_task */
    __atomic_store_n(&s_active_net, 1, __ATOMIC_SEQ_CST);
    BaseType_t r1 = xTaskCreatePinnedToCoreWithCaps(
        network_task, "net_task", 6144, net_ctx, 5, &s_net_task_handle, 0,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (r1 != pdPASS) {
        ESP_LOGW(TAG, "net_task PSRAM fail ret=%d, trying internal", r1);
        r1 = xTaskCreatePinnedToCore(network_task, "net_task", 6144, net_ctx, 5, &s_net_task_handle, 0);
    }
    if (r1 != pdPASS) {
        ESP_LOGE(TAG, "net_task create failed ret=%d", r1);
        __atomic_store_n(&s_active_net, 0, __ATOMIC_SEQ_CST);
        free(net_ctx);
        free(url_copy);
        s_is_playing = false;
        xSemaphoreGive(s_audio_mtx);
        return ESP_ERR_NO_MEM;
    }

    /* play_task */
    __atomic_store_n(&s_active_play, 1, __ATOMIC_SEQ_CST);
    BaseType_t r2 = xTaskCreatePinnedToCoreWithCaps(
        pfunc, "play_task", 12288, (void *)(intptr_t)my_gen, 7, &s_play_task_handle, 0,
        MALLOC_CAP_SPIRAM | MALLOC_CAP_8BIT);
    if (r2 != pdPASS) {
        ESP_LOGW(TAG, "play_task PSRAM fail ret=%d, trying internal 8192", r2);
        r2 = xTaskCreatePinnedToCore(pfunc, "play_task", 8192, (void *)(intptr_t)my_gen, 7, &s_play_task_handle, 0);
    }
    if (r2 != pdPASS) {
        ESP_LOGE(TAG, "play_task create failed ret=%d", r2);
        __atomic_store_n(&s_active_play, 0, __ATOMIC_SEQ_CST);
        /* let net_task exit on its own: signal via gen */
        s_is_playing = false;
        s_play_gen++;
        xSemaphoreGive(s_audio_mtx);
        return ESP_ERR_NO_MEM;
    }

    ESP_LOGI(TAG, "Both tasks created. Heap: internal=%u PSRAM=%u",
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_INTERNAL),
             (unsigned)heap_caps_get_free_size(MALLOC_CAP_SPIRAM));
    ESP_LOGI(TAG, "Streaming started: %s", url);

    xSemaphoreGive(s_audio_mtx);
    return ESP_OK;
}

void audio_player_stop(void) {
    /* �� ����������� s_compressed_buf: tasks may still hold a reference.
       Buffer is reused on the next audio_player_play(). */
    if (!s_audio_mtx) return;
    if (xSemaphoreTake(s_audio_mtx, portMAX_DELAY) != pdTRUE) return;
    bool was_playing = s_is_playing;
    s_is_playing = false;
    s_play_gen++;
    if (s_eq_mtx) xSemaphoreTake(s_eq_mtx, portMAX_DELAY);
    eq_close_locked();
    if (s_eq_mtx) xSemaphoreGive(s_eq_mtx);
    xSemaphoreGive(s_audio_mtx);
    ESP_LOGI(TAG, "Streaming stop requested");
    if (was_playing) notify_event(AUDIO_PLAYER_EVT_STOPPED, NULL);
}

void audio_player_set_volume(int volume) {
    if (volume < 0) volume = 0;
    if (volume > 100) volume = 100;
    s_volume = volume;
}

void audio_player_save_volume(void) {
    if (s_nvs_save_task) xTaskNotifyGive(s_nvs_save_task);
}

int audio_player_get_volume(void) {
    return s_volume;
}

/* === Public EQ API === */
esp_err_t audio_player_set_eq_band(int band, float gain_db)
{
    if (band < 0 || band >= EQ_BANDS) return ESP_ERR_INVALID_ARG;
    if (!s_eq_mtx) return ESP_ERR_INVALID_STATE;
    if (gain_db < -12.0f) gain_db = -12.0f;
    if (gain_db >  12.0f) gain_db =  12.0f;

    /* Deferred apply: store value + flag. play_task/aac_play_task will
       call esp_ae_eq_set_filter_para() on next frame (~26 ms).
       This avoids holding s_eq_mtx during HTTP handler and eliminates
       the race between httpd (prio 5) and play_task (prio 7). */
    s_eq_gains[band] = gain_db;
    s_eq_dirty[band] = true;
    if (s_nvs_save_task) xTaskNotifyGive(s_nvs_save_task);
    ESP_LOGI(TAG, "EQ band %d -> %.1f dB (queued+persist)", band, gain_db);
    return ESP_OK;
}

esp_err_t audio_player_get_eq_band(int band, float *gain_db)
{
    if (band < 0 || band >= EQ_BANDS || !gain_db) return ESP_ERR_INVALID_ARG;
    *gain_db = s_eq_gains[band];
    return ESP_OK;
}