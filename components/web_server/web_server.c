#include "web_server.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "cJSON.h"
#include "station_store.h"
#include "ui_radio.h"
#include "audio_player.h"
#include "lvgl.h"

#include <string.h>
#include <stdlib.h>
#include <stdio.h>

static const char *TAG = "WEB_SRV";
static httpd_handle_t s_server = NULL;

/* ============================================================
 * HTML page (embedded)
 * ============================================================ */
static const char *HTML_PAGE = R"rawliteral(
<!DOCTYPE html>
<html lang="ru">
<head>
<meta charset="UTF-8">
<meta name="viewport" content="width=device-width, initial-scale=1.0">
<title>Pogoda Radio — Управление</title>
<style>
  * { box-sizing: border-box; }
  body { font-family: system-ui, -apple-system, sans-serif; background: #1a0e2e; color: #fff;
         padding: 20px; max-width: 760px; margin: 0 auto; line-height: 1.4; }
  h1 { color: #3B82F6; border-bottom: 2px solid #3B82F6; padding-bottom: 10px; margin-top: 0; }
  h2 { margin-top: 28px; }
  .form-group { margin-bottom: 12px; }
  label { display: block; margin-bottom: 4px; font-size: 13px; color: #a78bfa; }
  input[type="text"], input[type="url"] {
    width: 100%; padding: 10px; border-radius: 8px; border: 1px solid #3a2a5a;
    background: #141020; color: #fff; font-size: 14px; outline: none; transition: border-color .15s;
  }
  input:focus { border-color: #3B82F6; }
  button { background: #3B82F6; color: #fff; border: none; padding: 10px 20px;
           border-radius: 8px; cursor: pointer; font-size: 15px; font-weight: 600;
           transition: filter .12s, transform .1s; }
  button:hover { filter: brightness(1.1); }
  button:active { transform: scale(0.98); }
  button.danger { background: #EF4444; padding: 6px 10px; font-size: 13px; }
  button.danger:hover { filter: brightness(1.15); }
  button.edit { background: #7C3AED; padding: 6px 10px; font-size: 13px; }
  button.edit:hover { filter: brightness(1.15); }
  button.ghost { background: #4b5563; }
  li.selected { border: 2px solid #3B82F6; background: #2a2a4a; }
  .row-actions { display: flex; gap: 6px; flex-shrink: 0; }
  ul { list-style: none; padding: 0; margin: 0; }
  li { background: #2a2a3a; margin-bottom: 8px; padding: 12px 14px; border-radius: 8px;
       display: flex; justify-content: space-between; align-items: center; gap: 12px; flex-wrap: wrap; }
  .station-info { flex: 1; min-width: 220px; overflow: hidden; }
  .station-name { font-weight: 600; margin-bottom: 4px; }
  .station-url { font-size: 12px; color: #93c5fd; word-break: break-all; font-family: monospace; }
  .status { margin: 12px 0; padding: 10px 14px; border-radius: 8px; display: none; font-size: 14px; }
  .status.success { background: #064E3B; color: #6EE7B7; display: block; }
  .status.error { background: #7F1D1D; color: #FCA5A5; display: block; }
  .empty { color: #888; text-align: center; padding: 20px; font-style: italic; }
  .hint { font-size: 11px; color: #6b7280; margin-top: 4px; }
  .mode-badge { display: inline-block; font-size: 11px; padding: 3px 8px; border-radius: 4px;
                background: #7C3AED; color: #fff; margin-left: 8px; vertical-align: middle; }
  .hidden { display: none; }

  /* EQ */
  .eq-container { background: #2a2a3a; padding: 16px; border-radius: 8px; }
  .eq-band { display: grid; grid-template-columns: 70px 1fr 70px; gap: 12px; align-items: center; margin-bottom: 10px; }
  .eq-band:last-of-type { margin-bottom: 14px; }
  .eq-band label { font-size: 13px; color: #a78bfa; font-weight: 600; margin: 0; }
  .eq-band input[type="range"] {
    -webkit-appearance: none; appearance: none; width: 100%; height: 4px;
    border-radius: 2px; background: #141020; outline: none;
  }
  .eq-band input[type="range"]::-webkit-slider-thumb {
    -webkit-appearance: none; width: 16px; height: 16px; border-radius: 50%;
    background: #3B82F6; cursor: pointer; box-shadow: 0 0 0 3px rgba(59,130,246,.3);
  }
  .eq-band input[type="range"]::-moz-range-thumb {
    width: 16px; height: 16px; border: 0; border-radius: 50%; background: #3B82F6; cursor: pointer;
  }
  .eq-val { font-size: 12px; color: #93c5fd; font-family: monospace; text-align: right; }
</style>
</head>
<body>
<h1>📻 Pogoda Radio<span id="mode-badge" class="mode-badge hidden">Редактирование</span></h1>

<h2>Добавить / изменить станцию</h2>
<div class="form-group">
  <label for="name">Название станции</label>
  <input type="text" id="name" placeholder="Например, SomaFM" maxlength="64" autocomplete="off">
</div>
<div class="form-group">
  <label for="url">URL потока</label>
  <input type="url" id="url" placeholder="https://..." maxlength="256" autocomplete="off">
  <div class="hint">MP3 / AAC stream URL. Протокол http:// или https:// можно опустить.</div>
</div>
<button id="submit-btn" onclick="submitForm()">Добавить станцию</button>
<button id="cancel-btn" class="ghost hidden" onclick="cancelEdit()">Отмена</button>
<div id="status" class="status"></div>

<h2>Список станций (<span id="count">0</span>)</h2>
<div style="display:flex; justify-content: flex-end; gap: 10px; margin-bottom: 10px;">
  <button class="ghost" onclick="moveSelected(-1)" id="btn-up" disabled>↑ Вверх</button>
  <button class="ghost" onclick="moveSelected(1)" id="btn-down" disabled>↓ Вниз</button>
</div>
<ul id="stations-list"><li class="empty">Загрузка...</li></ul>

<h2>Эквалайзер</h2>
<div class="eq-container">
  <div class="eq-band">
    <label>100 Hz</label>
    <input type="range" min="-12" max="12" step="0.5" value="0" data-band="0" oninput="onEqInput(this)">
    <span class="eq-val">0.0 dB</span>
  </div>
  <div class="eq-band">
    <label>400 Hz</label>
    <input type="range" min="-12" max="12" step="0.5" value="0" data-band="1" oninput="onEqInput(this)">
    <span class="eq-val">0.0 dB</span>
  </div>
  <div class="eq-band">
    <label>1 kHz</label>
    <input type="range" min="-12" max="12" step="0.5" value="0" data-band="2" oninput="onEqInput(this)">
    <span class="eq-val">0.0 dB</span>
  </div>
  <div class="eq-band">
    <label>3 kHz</label>
    <input type="range" min="-12" max="12" step="0.5" value="0" data-band="3" oninput="onEqInput(this)">
    <span class="eq-val">0.0 dB</span>
  </div>
  <div class="eq-band">
    <label>8 kHz</label>
    <input type="range" min="-12" max="12" step="0.5" value="0" data-band="4" oninput="onEqInput(this)">
    <span class="eq-val">0.0 dB</span>
  </div>
  <button class="ghost" onclick="resetEq()">Сбросить EQ</button>
</div>

<script>
  /* ============ Stations ============ */
  const statusEl = document.getElementById('status');
  const listEl = document.getElementById('stations-list');
  const countEl = document.getElementById('count');
  const nameEl = document.getElementById('name');
  const urlEl = document.getElementById('url');
  const submitBtn = document.getElementById('submit-btn');
  const cancelBtn = document.getElementById('cancel-btn');
  const modeBadge = document.getElementById('mode-badge');

  let editingId = -1;
  let selectedIdx = -1;
  let stationsCache = [];

  function showStatus(msg, isError) {
    statusEl.textContent = msg;
    statusEl.className = 'status ' + (isError ? 'error' : 'success');
    clearTimeout(showStatus._t);
    showStatus._t = setTimeout(() => { statusEl.className = 'status'; }, 3500);
  }
  function esc(text) {
    const d = document.createElement('div'); d.textContent = text; return d.innerHTML;
  }
  function setMode(edit, name, url, id) {
    editingId = edit ? id : -1;
    nameEl.value = edit ? name : '';
    urlEl.value = edit ? url : '';
    if (edit) {
      submitBtn.textContent = 'Сохранить изменения';
      cancelBtn.classList.remove('hidden');
      modeBadge.classList.remove('hidden');
      nameEl.focus();
    } else {
      submitBtn.textContent = 'Добавить станцию';
      cancelBtn.classList.add('hidden');
      modeBadge.classList.add('hidden');
    }
  }
  function editStation(id) {
    const st = stationsCache.find(s => s.id === id);
    if (!st) return;
    setMode(true, st.name, st.url, id);
    window.scrollTo({ top: 0, behavior: 'smooth' });
  }
  function cancelEdit() { setMode(false); statusEl.className = 'status'; }

  async function loadStations() {
      try {
        const r = await fetch('/api/stations');
        if (!r.ok) throw new Error('HTTP ' + r.status);
        const data = await r.json();
        stationsCache = data;
        countEl.textContent = data.length;
        
        if (!data.length) {
          listEl.innerHTML = '<li class="empty">Список пуст. Добавьте первую станцию.</li>';
          selectedIdx = -1;
          selectStation(-1);
          return;
        }
        
        listEl.innerHTML = data.map((st, idx) => `
          <li class="${idx === selectedIdx ? 'selected' : ''}" onclick="selectStation(${idx})">
            <div class="station-info">
              <div class="station-name">${esc(st.name)}</div>
              <div class="station-url">${esc(st.url)}</div>
            </div>
            <div class="row-actions">
              <button class="edit" onclick="event.stopPropagation(); editStation(${st.id})" title="Редактировать">✎</button>
              <button class="danger" onclick="event.stopPropagation(); delStation(${st.id})" title="Удалить">✕</button>
            </div>
          </li>`).join('');
          
        selectStation(selectedIdx);
      } catch (e) {
        listEl.innerHTML = '<li class="empty">Ошибка загрузки: ' + esc(e.message) + '</li>';
      }
    }

    function selectStation(idx) {
      selectedIdx = idx;
      const items = document.querySelectorAll('#stations-list li');
      items.forEach((el, i) => {
        if (i === idx) el.classList.add('selected');
        else el.classList.remove('selected');
      });
      const btnUp = document.getElementById('btn-up');
      const btnDown = document.getElementById('btn-down');
      if (btnUp && btnDown) {
        btnUp.disabled = (idx <= 0);
        btnDown.disabled = (idx < 0 || idx >= stationsCache.length - 1);
      }
    }

    function moveSelected(dir) {
      if (selectedIdx < 0) return;
      let target = selectedIdx + dir;
      if (target < 0 || target >= stationsCache.length) return;
      moveStation(selectedIdx, dir);
    }

    async function moveStation(id, dir) {
      try {
        const r = await fetch('/api/stations/move', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ id, dir })
        });
        if (!r.ok) throw new Error('HTTP ' + r.status);
        selectedIdx += dir;
        loadStations();
      } catch (e) { showStatus('Ошибка перемещения: ' + e.message, true); }
    }

    async function submitForm() {
    const name = nameEl.value.trim();
    const url = urlEl.value.trim();
    if (!name || !url) { showStatus('Заполните оба поля', true); return; }
    const isEdit = editingId >= 0;
    const body = isEdit ? JSON.stringify({ id: editingId, name, url }) : JSON.stringify({ name, url });
    const method = isEdit ? 'PUT' : 'POST';
    try {
      const r = await fetch('/api/stations', {
        method,
        headers: { 'Content-Type': 'application/json' },
        body
      });
      if (!r.ok) throw new Error(await r.text() || ('HTTP ' + r.status));
      showStatus(isEdit ? 'Изменения сохранены' : 'Станция добавлена', false);
      setMode(false);
      loadStations();
    } catch (e) { showStatus('Ошибка: ' + e.message, true); }
  }

  async function delStation(id) {
    if (!confirm('Удалить эту станцию?')) return;
    if (editingId === id) setMode(false);
    try {
      const r = await fetch('/api/stations?id=' + id, { method: 'DELETE' });
      if (!r.ok) throw new Error(await r.text() || ('HTTP ' + r.status));
      showStatus('Станция удалена', false);
      loadStations();
    } catch (e) { showStatus('Ошибка удаления: ' + e.message, true); }
  }

  /* ============ EQ ============ */
  async function loadEq() {
    try {
      const r = await fetch('/api/eq');
      if (!r.ok) return;
      const d = await r.json();
      document.querySelectorAll('.eq-band input[type="range"]').forEach((el, i) => {
        el.value = d.bands[i];
        el.nextElementSibling.textContent = parseFloat(d.bands[i]).toFixed(1) + ' dB';
      });
    } catch (e) { console.warn('EQ load failed', e); }
  }
  let eqDebounce = {};
  function onEqInput(el) {
    const band = parseInt(el.dataset.band);
    const gain = parseFloat(el.value);
    el.nextElementSibling.textContent = gain.toFixed(1) + ' dB';
    clearTimeout(eqDebounce[band]);
    eqDebounce[band] = setTimeout(() => {
      fetch('/api/eq', {
        method: 'POST',
        headers: { 'Content-Type': 'application/json' },
        body: JSON.stringify({ band, gain })
      }).catch(e => console.warn('EQ set failed', e));
    }, 80);
  }
  async function resetEq() {
    for (let i = 0; i < 5; i++) {
      const el = document.querySelector(`.eq-band input[data-band="${i}"]`);
      el.value = 0;
      el.nextElementSibling.textContent = '0.0 dB';
      try {
        await fetch('/api/eq', {
          method: 'POST',
          headers: { 'Content-Type': 'application/json' },
          body: JSON.stringify({ band: i, gain: 0 })
        });
      } catch (e) { console.warn('EQ reset failed', e); }
    }
  }

  /* ============ Init ============ */
  loadStations();
  loadEq();
</script>
</body>
</html>
)rawliteral";

/* ============================================================
 * Helpers
 * ============================================================ */
static void refresh_ui_async(void *arg)
{
    (void)arg;
    ui_radio_refresh_list();
}

/* ============================================================
 * Station handlers
 * ============================================================ */
static esp_err_t root_get_handler(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, HTML_PAGE, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_stations_get_handler(httpd_req_t *req)
{
    int count = station_store_get_count();
    cJSON *root = cJSON_CreateArray();
    if (!root) { httpd_resp_send_500(req); return ESP_FAIL; }
    for (int i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        if (!item) continue;
        cJSON_AddNumberToObject(item, "id", i);
        cJSON_AddStringToObject(item, "name", station_store_get_name(i) ?: "");
        cJSON_AddStringToObject(item, "url",  station_store_get_url(i)  ?: "");
        cJSON_AddItemToArray(root, item);
    }
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (!json) { httpd_resp_send_500(req); return ESP_FAIL; }
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return r;
}

static esp_err_t api_stations_post_handler(httpd_req_t *req)
{
    char buf[512];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body"); return ESP_FAIL; }
    buf[ret] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON"); return ESP_FAIL; }
    cJSON *name_item = cJSON_GetObjectItem(root, "name");
    cJSON *url_item  = cJSON_GetObjectItem(root, "url");
    if (!cJSON_IsString(name_item) || !cJSON_IsString(url_item) ||
        !name_item->valuestring[0] || !url_item->valuestring[0]) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing name or url");
        return ESP_FAIL;
    }
    char name[STORE_NAME_LEN];
    char url[STORE_URL_LEN];
    strncpy(name, name_item->valuestring, sizeof(name) - 1); name[sizeof(name) - 1] = 0;
    strncpy(url,  url_item->valuestring,  sizeof(url)  - 1); url[sizeof(url)   - 1] = 0;
    cJSON_Delete(root);

    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        char tmp[STORE_URL_LEN + 16];
        snprintf(tmp, sizeof(tmp), "https://%s", url);
        strncpy(url, tmp, sizeof(url) - 1); url[sizeof(url) - 1] = 0;
    }
    int cnt = station_store_get_count();
    for (int i = 0; i < cnt; i++) {
        const char *u = station_store_get_url(i);
        if (u && strcmp(u, url) == 0) {
            httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Station with this URL already exists");
            return ESP_FAIL;
        }
    }
    if (cnt >= STORE_MAX_STATIONS) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Station list is full");
        return ESP_FAIL;
    }
    esp_err_t err = station_store_add(name, url);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "station_store_add failed: %d", err);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to save station");
        return ESP_FAIL;
    }
    lv_async_call(refresh_ui_async, NULL);
    ESP_LOGI(TAG, "Added via web: %s (%s)", name, url);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

static esp_err_t api_stations_put_handler(httpd_req_t *req)
{
    char buf[512];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body"); return ESP_FAIL; }
    buf[ret] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON"); return ESP_FAIL; }
    cJSON *id_item   = cJSON_GetObjectItem(root, "id");
    cJSON *name_item = cJSON_GetObjectItem(root, "name");
    cJSON *url_item  = cJSON_GetObjectItem(root, "url");
    if (!cJSON_IsNumber(id_item) || !cJSON_IsString(name_item) || !cJSON_IsString(url_item) ||
        !name_item->valuestring[0] || !url_item->valuestring[0]) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing id/name/url");
        return ESP_FAIL;
    }
    int id = (int)id_item->valuedouble;
    char name[STORE_NAME_LEN];
    char url[STORE_URL_LEN];
    strncpy(name, name_item->valuestring, sizeof(name) - 1); name[sizeof(name) - 1] = 0;
    strncpy(url,  url_item->valuestring,  sizeof(url)  - 1); url[sizeof(url)   - 1] = 0;
    cJSON_Delete(root);
    if (strncmp(url, "http://", 7) != 0 && strncmp(url, "https://", 8) != 0) {
        char tmp[STORE_URL_LEN + 16];
        snprintf(tmp, sizeof(tmp), "https://%s", url);
        strncpy(url, tmp, sizeof(url) - 1); url[sizeof(url) - 1] = 0;
    }
    esp_err_t err = station_store_update(id, name, url);
    if (err == ESP_ERR_INVALID_STATE) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Another station with this URL already exists");
        return ESP_FAIL;
    }
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "station_store_update(%d) failed: %d", id, err);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to update station");
        return ESP_FAIL;
    }
    lv_async_call(refresh_ui_async, NULL);
    ESP_LOGI(TAG, "Updated via web: idx=%d name=%s url=%s", id, name, url);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

static esp_err_t api_stations_move_handler(httpd_req_t *req)
{
    char buf[128];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body"); return ESP_FAIL; }
    buf[ret] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON"); return ESP_FAIL; }
    
    cJSON *id_item = cJSON_GetObjectItem(root, "id");
    cJSON *dir_item = cJSON_GetObjectItem(root, "dir");
    if (!cJSON_IsNumber(id_item) || !cJSON_IsNumber(dir_item)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing id or dir");
        return ESP_FAIL;
    }
    
    int id = (int)id_item->valuedouble;
    int dir = (int)dir_item->valuedouble;
    cJSON_Delete(root);
    
    int target_id = id + dir;
    if (target_id < 0 || target_id >= station_store_get_count()) {
        httpd_resp_sendstr(req, "{\"status\":\"ignored\"}");
        return ESP_OK;
    }
    
    esp_err_t err = station_store_move(id, target_id);
    if (err != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to move station");
        return ESP_FAIL;
    }
    lv_async_call(refresh_ui_async, NULL);
    ESP_LOGI(TAG, "Moved station %d to %d", id, target_id);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

static esp_err_t api_stations_delete_handler(httpd_req_t *req)
{
    char qs[64];
    if (httpd_req_get_url_query_str(req, qs, sizeof(qs)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing query string (?id=N)");
        return ESP_FAIL;
    }
    char id_str[16];
    if (httpd_query_key_value(qs, "id", id_str, sizeof(id_str)) != ESP_OK) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing 'id' parameter");
        return ESP_FAIL;
    }
    char *endp = NULL;
    long id_long = strtol(id_str, &endp, 10);
    if (endp == id_str || *endp != '\0') {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid 'id' (not a number)");
        return ESP_FAIL;
    }
    if (id_long < 0 || id_long >= station_store_get_count()) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid 'id' (out of range)");
        return ESP_FAIL;
    }
    int id = (int)id_long;
    esp_err_t err = station_store_remove(id);
    if (err != ESP_OK) {
        ESP_LOGE(TAG, "station_store_remove(%d) failed: %d", id, err);
        httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Failed to remove station");
        return ESP_FAIL;
    }
    lv_async_call(refresh_ui_async, NULL);
    ESP_LOGI(TAG, "Removed via web: index %d", id);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

/* ============================================================
 * EQ handlers
 * ============================================================ */
static esp_err_t api_eq_get_handler(httpd_req_t *req)
{
    float g[5] = {0,0,0,0,0};
    for (int i = 0; i < 5; i++) audio_player_get_eq_band(i, &g[i]);
    char buf[160];
    snprintf(buf, sizeof(buf), "{\"bands\":[%.2f,%.2f,%.2f,%.2f,%.2f]}",
             g[0], g[1], g[2], g[3], g[4]);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_set_hdr(req, "Cache-Control", "no-cache");
    return httpd_resp_send(req, buf, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_eq_post_handler(httpd_req_t *req)
{
    char buf[128];
    int ret = httpd_req_recv(req, buf, sizeof(buf) - 1);
    if (ret <= 0) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty body"); return ESP_FAIL; }
    buf[ret] = '\0';
    cJSON *root = cJSON_Parse(buf);
    if (!root) { httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON"); return ESP_FAIL; }
    cJSON *b = cJSON_GetObjectItem(root, "band");
    cJSON *g = cJSON_GetObjectItem(root, "gain");
    if (!cJSON_IsNumber(b) || !cJSON_IsNumber(g)) {
        cJSON_Delete(root);
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Missing band/gain");
        return ESP_FAIL;
    }
    int band = (int)b->valuedouble;
    float gain = (float)g->valuedouble;
    cJSON_Delete(root);
    esp_err_t err = audio_player_set_eq_band(band, gain);
    if (err == ESP_ERR_INVALID_ARG) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid band (must be 0..4)");
        return ESP_FAIL;
    }
    if (err == ESP_ERR_INVALID_STATE) {
        httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "EQ not initialized");
        return ESP_FAIL;
    }
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}");
    return ESP_OK;
}

/* ============================================================
 * Start / Stop
 * ============================================================ */
esp_err_t web_server_start(void)
{
    if (s_server) return ESP_OK;
    station_store_init();

    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable   = true;
    config.max_uri_handlers   = 16;
    config.stack_size         = 6144;

    ESP_LOGI(TAG, "Starting HTTP server on port %d", config.server_port);
    if (httpd_start(&s_server, &config) != ESP_OK) {
        ESP_LOGE(TAG, "httpd_start failed");
        s_server = NULL;
        return ESP_FAIL;
    }

    httpd_uri_t u_root      = { .uri = "/",             .method = HTTP_GET,    .handler = root_get_handler,             .user_ctx = NULL };
    httpd_uri_t u_api_get   = { .uri = "/api/stations", .method = HTTP_GET,    .handler = api_stations_get_handler,     .user_ctx = NULL };
    httpd_uri_t u_api_post  = { .uri = "/api/stations", .method = HTTP_POST,   .handler = api_stations_post_handler,    .user_ctx = NULL };
    httpd_uri_t u_api_put   = { .uri = "/api/stations", .method = HTTP_PUT,    .handler = api_stations_put_handler,     .user_ctx = NULL };
    httpd_uri_t u_api_del   = { .uri = "/api/stations", .method = HTTP_DELETE, .handler = api_stations_delete_handler,  .user_ctx = NULL };
    httpd_uri_t u_api_move  = { .uri = "/api/stations/move", .method = HTTP_POST, .handler = api_stations_move_handler, .user_ctx = NULL };
    httpd_uri_t u_api_eq_g  = { .uri = "/api/eq",       .method = HTTP_GET,    .handler = api_eq_get_handler,           .user_ctx = NULL };
    httpd_uri_t u_api_eq_p  = { .uri = "/api/eq",       .method = HTTP_POST,   .handler = api_eq_post_handler,          .user_ctx = NULL };

    httpd_register_uri_handler(s_server, &u_root);
    httpd_register_uri_handler(s_server, &u_api_get);
    httpd_register_uri_handler(s_server, &u_api_post);
    httpd_register_uri_handler(s_server, &u_api_put);
    httpd_register_uri_handler(s_server, &u_api_del);
    httpd_register_uri_handler(s_server, &u_api_move);
    httpd_register_uri_handler(s_server, &u_api_eq_g);
    httpd_register_uri_handler(s_server, &u_api_eq_p);

    ESP_LOGI(TAG, "HTTP server ready. Open http://<device-ip>/ in browser.");
    return ESP_OK;
}

void web_server_stop(void)
{
    if (s_server) {
        httpd_stop(s_server);
        s_server = NULL;
        ESP_LOGI(TAG, "HTTP server stopped");
    }
}
