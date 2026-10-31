#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

/* ============================================================
 * Playback lifecycle events.
 *
 *   PLAYING: first frame successfully decoded and sent to I2S.
 *   STOPPED: user called audio_player_stop() (clean stop).
 *   ERROR:   connect/decode failure. `reason` describes the cause.
 *            Pipeline is auto-stopped; UI should show "Error"
 *            and allow retry via audio_player_play() again.
 *
 * Callback is invoked from audio-task context (NOT the LVGL thread).
 * Use lv_async_call() inside the handler if you need to touch the UI.
 * Pass NULL to unregister.
 * ============================================================ */
typedef enum {
    AUDIO_PLAYER_EVT_PLAYING = 0,
    AUDIO_PLAYER_EVT_STOPPED,
    AUDIO_PLAYER_EVT_ERROR,
} audio_player_event_t;

typedef void (*audio_player_event_cb_t)(audio_player_event_t evt, const char *reason);

void audio_player_set_event_cb(audio_player_event_cb_t cb);

/* Codec of the currently-active (or last) stream. */
typedef enum {
    AUDIO_CODEC_NONE = 0,
    AUDIO_CODEC_MP3,
    AUDIO_CODEC_AAC,
} audio_player_codec_t;

audio_player_codec_t audio_player_get_codec(void);

/* Heuristic: guess codec from URL (same logic used internally by play()).
   Returns AUDIO_CODEC_AAC or AUDIO_CODEC_MP3. Useful for UI badges
   before play() is called. */
audio_player_codec_t audio_player_url_codec(const char *url);

esp_err_t audio_player_init(int bclk_pin, int ws_pin, int dout_pin);
void audio_player_load_volume(void);
esp_err_t audio_player_play(const char *url);
void audio_player_stop(void);
void audio_player_set_volume(int volume);
void audio_player_save_volume(void);
int audio_player_get_volume(void);

/* 5-band equalizer control (100 / 400 / 1k / 3k / 8k Hz, Q=1.0).
   gain_db range: [-12.0 .. +12.0] dB. band index: [0..4].
   Returns ESP_ERR_INVALID_STATE if audio_player_init() has not run yet.
   Settings persist across stream changes (same sample rate) via internal
   esp_ae_eq_reset(); on sample-rate change EQ is recreated with same gains. */
esp_err_t audio_player_set_eq_band(int band, float gain_db);
esp_err_t audio_player_get_eq_band(int band, float *gain_db);

#ifdef __cplusplus
}
#endif
