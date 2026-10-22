#pragma once

#include "esp_err.h"

#ifdef __cplusplus
extern "C" {
#endif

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
