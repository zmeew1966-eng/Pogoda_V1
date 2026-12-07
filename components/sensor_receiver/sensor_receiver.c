/* PATCH_RX_USE_MGR: единый источник whitelist = sensor_manager */
#include "sensor_receiver.h"
#include "sensor_protocol.h"
#include "sensor_manager.h"
#include "esp_now.h"
#include "esp_wifi.h"
#include "esp_mac.h"
#include "esp_log.h"
#include <string.h>

static const char *TAG = "SENSOR_RX";

static void send_join_ack(uint8_t sensor_id) {
    uint8_t my_mac[6];
    esp_read_mac(my_mac, ESP_MAC_WIFI_STA);
    wifi_ap_record_t ap_info;
    uint8_t channel = 1;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) channel = ap_info.primary;

    sensor_join_ack_t ack = {0};
    ack.proto_ver    = SENSOR_PROTO_VER;
    ack.msg_type     = SENSOR_MSG_JOIN_ACK;
    ack.sensor_id    = sensor_id;
    memcpy(ack.station_mac, my_mac, 6);
    ack.wifi_channel = channel;
    ack.interval_s   = SENSOR_DEFAULT_INTERVAL_S;

    uint8_t bcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    esp_now_peer_info_t bp = {0};
    memcpy(bp.peer_addr, bcast, 6);
    bp.channel = channel;
    bp.ifidx   = WIFI_IF_STA;
    bp.encrypt = false;
    if (esp_now_add_peer(&bp) != ESP_OK) esp_now_mod_peer(&bp);
    esp_err_t r = esp_now_send(bcast, (uint8_t*)&ack, sizeof(ack));
    ESP_LOGI(TAG, "Sent JOIN_ACK: %s (ID=%d, Ch=%d)", esp_err_to_name(r), sensor_id, channel);
}

static void espnow_recv_cb(const esp_now_recv_info_t *recv_info,
                           const uint8_t *data, int data_len)
{
    if (data == NULL || data_len == 0) return;
    uint8_t msg_type = data[1];
    const uint8_t *mac = recv_info->src_addr;
    ESP_LOGI(TAG, ">>> RAW RX: len=%d type=0x%02X", data_len, msg_type);

    if (msg_type == SENSOR_MSG_JOIN && data_len == sizeof(sensor_join_t)) {
        const sensor_join_t *pkt = (const sensor_join_t*)data;
        if (!sensor_manager_is_pairing_enabled()) {
            ESP_LOGW(TAG, "Pairing mode OFF. Ignoring JOIN.");
            return;
        }
        uint8_t new_id = 0;
        if (sensor_manager_add(mac, pkt->name_hint, &new_id) == ESP_OK) {
            send_join_ack(new_id);
        } else {
            ESP_LOGE(TAG, "Whitelist FULL");
        }
        return;
    }

    if (msg_type == SENSOR_MSG_DATA && data_len == sizeof(sensor_data_t)) {
        const sensor_data_t *pkt = (const sensor_data_t*)data;
        uint8_t known_id = 0;
        if (!sensor_manager_is_known_mac(mac, &known_id)) {
            ESP_LOGW(TAG, "DATA from UNKNOWN MAC %02X:%02X:%02X:%02X:%02X:%02X. Ignored.",
                     mac[0],mac[1],mac[2],mac[3],mac[4],mac[5]);
            return;
        }
        if (!sensor_proto_check_ver(pkt->proto_ver)) {
            ESP_LOGW(TAG, "Proto mismatch");
            return;
        }
        sensor_manager_update(known_id, mac, pkt);
        /* PATCH_SEND_PENDING_INTERVAL: если есть ожидающий интервал, отправляем его */
        uint16_t pending_int = sensor_manager_get_pending_interval(known_id);
        if (pending_int > 0) {
            sensor_receiver_send_set_interval(mac, pending_int);
            sensor_manager_set_pending_interval(known_id, 0);
        }
        ESP_LOGI(TAG, "DATA id=%d T=%.1f H=%.1f P=%.1f Bat=%.2f",
                 known_id, pkt->temp_aht, pkt->humidity,
                 pkt->press_mmhg, pkt->vbat);
    }
}

void sensor_receiver_init(void) {
    ESP_LOGI(TAG, "Initializing ESP-NOW receiver (delegating to sensor_manager)...");
    ESP_ERROR_CHECK(esp_now_init());
    ESP_ERROR_CHECK(esp_now_register_recv_cb(espnow_recv_cb));
    ESP_LOGI(TAG, "ESP-NOW receiver ready.");
}/* PATCH_TX_RESET: remote factory-reset command to a sensor (broadcast, addressed by target MAC) */
esp_err_t sensor_receiver_send_reset(const uint8_t *target_mac) {
    uint8_t my_mac[6];
    esp_read_mac(my_mac, ESP_MAC_WIFI_STA);
    wifi_ap_record_t ap_info;
    uint8_t channel = 1;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) channel = ap_info.primary;
    sensor_reset_t r = {0};
    r.proto_ver = SENSOR_PROTO_VER;
    r.msg_type  = SENSOR_MSG_RESET;
    memcpy(r.target_mac, target_mac, 6);
    memcpy(r.station_mac, my_mac, 6);
    uint8_t bcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    esp_now_peer_info_t bp = {0};
    memcpy(bp.peer_addr, bcast, 6);
    bp.channel = channel;
    bp.ifidx   = WIFI_IF_STA;
    bp.encrypt = false;
    if (esp_now_add_peer(&bp) != ESP_OK) esp_now_mod_peer(&bp);
    esp_err_t err = esp_now_send(bcast, (uint8_t*)&r, sizeof(r));
    ESP_LOGI(TAG, "Sent RESET to %02X:%02X:%02X:%02X:%02X:%02X: %s",
             target_mac[0],target_mac[1],target_mac[2],target_mac[3],target_mac[4],target_mac[5],
             esp_err_to_name(err));
    return err;
}


esp_err_t sensor_receiver_send_set_interval(const uint8_t *target_mac, uint16_t interval_s) {
    uint8_t my_mac[6]; esp_read_mac(my_mac, ESP_MAC_WIFI_STA);
    wifi_ap_record_t ap_info; uint8_t channel = 1;
    if (esp_wifi_sta_get_ap_info(&ap_info) == ESP_OK) channel = ap_info.primary;
    sensor_set_interval_t si = {0};
    si.proto_ver = SENSOR_PROTO_VER; si.msg_type = SENSOR_MSG_SET_INTERVAL;
    memcpy(si.target_mac, target_mac, 6); si.interval_s = interval_s;
    uint8_t bcast[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    esp_now_peer_info_t bp = {0}; memcpy(bp.peer_addr, bcast, 6); bp.channel = channel; bp.ifidx = WIFI_IF_STA; bp.encrypt = false;
    if (esp_now_add_peer(&bp) != ESP_OK) esp_now_mod_peer(&bp);
    esp_err_t err = esp_now_send(bcast, (uint8_t*)&si, sizeof(si));
    ESP_LOGI(TAG, "Sent SET_INTERVAL to %02X:%02X:%02X:%02X:%02X:%02X: %s (interval=%u)",
             target_mac[0],target_mac[1],target_mac[2],target_mac[3],target_mac[4],target_mac[5], esp_err_to_name(err), interval_s);
    return err;
}