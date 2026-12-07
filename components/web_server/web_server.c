#include "web_server.h"
#include "esp_http_server.h"
#include "esp_log.h"
#include "cJSON.h"
#include "station_store.h"
#include "ui_radio.h"
#include "audio_player.h"
#include "lvgl.h"
#include <string.h>
#include "sensor_manager.h"
#include "sensor_receiver.h"
#include <stdlib.h>
#include <stdio.h>

// --- Предварительные объявления API датчиков ---
static esp_err_t api_get_sensors_handler(httpd_req_t *req);
static esp_err_t api_rename_sensor_handler(httpd_req_t *req);
static esp_err_t api_delete_sensor_handler(httpd_req_t *req);
static esp_err_t api_pairing_handler(httpd_req_t *req);
static esp_err_t api_set_interval_handler(httpd_req_t *req);
static esp_err_t api_delete_stale_handler(httpd_req_t *req);
// -----------------------------------------------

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
padding: 20px; max-width: 900px; margin: 0 auto; line-height: 1.4; }
header { display: flex; justify-content: space-between; align-items: center; border-bottom: 2px solid #3B82F6; padding-bottom: 10px; margin-bottom: 20px; }
h1 { color: #3B82F6; margin: 0; font-size: 24px; }
.nav-btn { background: transparent; border: 1px solid #3B82F6; color: #3B82F6; padding: 8px 16px; border-radius: 20px; cursor: pointer; transition: all 0.2s; }
.nav-btn:hover, .nav-btn.active { background: #3B82F6; color: white; }
.form-group { margin-bottom: 12px; }
label { display: block; margin-bottom: 4px; font-size: 13px; color: #a78bfa; }
input[type="text"], input[type="url"], input[type="number"] {
width: 100%; padding: 10px; border-radius: 8px; border: 1px solid #3a2a5a;
background: #141020; color: #fff; font-size: 14px; outline: none; transition: border-color .15s;
}
input:focus { border-color: #3B82F6; }
button.action-btn { background: #3B82F6; color: #fff; border: none; padding: 10px 20px;
border-radius: 8px; cursor: pointer; font-size: 15px; font-weight: 600;
transition: filter .12s, transform .1s; }
button.action-btn:hover { filter: brightness(1.1); }
button.danger { background: #EF4444; padding: 6px 10px; font-size: 13px; border-radius: 6px; color: white; border: none; cursor: pointer; }
button.edit { background: #7C3AED; padding: 6px 10px; font-size: 13px; border-radius: 6px; color: white; border: none; cursor: pointer; }
button.ghost { background: #4b5563; color: white; border: none; padding: 8px 16px; border-radius: 8px; cursor: pointer; }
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
.hidden { display: none !important; }
.eq-container { background: #2a2a3a; padding: 16px; border-radius: 8px; margin-top: 20px; }
.eq-band { display: grid; grid-template-columns: 70px 1fr 70px; gap: 12px; align-items: center; margin-bottom: 10px; }
.eq-band input[type="range"] { width: 100%; height: 4px; background: #141020; border-radius: 2px; appearance: none; }
.eq-band input[type="range"]::-webkit-slider-thumb { appearance: none; width: 16px; height: 16px; border-radius: 50%; background: #3B82F6; cursor: pointer; }
.eq-val { font-size: 12px; color: #93c5fd; font-family: monospace; text-align: right; }
.sensor-table { width: 100%; border-collapse: collapse; background: #2a2a3a; border-radius: 8px; overflow: hidden; margin-top: 15px; }
.sensor-table th { background: #1f1b2e; color: #a78bfa; padding: 12px; text-align: left; font-size: 13px; }
.sensor-table td { padding: 12px; border-bottom: 1px solid #3a2a5a; font-size: 14px; }
.sensor-table tr:last-child td { border-bottom: none; }
.sensor-input { background: #141020; border: 1px solid #3a2a5a; color: white; padding: 4px 8px; border-radius: 4px; width: 100px; }
.stale-bar { margin: 15px 0; padding: 12px; background: #2a2a3a; border-radius: 8px; display: flex; align-items: center; gap: 10px; flex-wrap: wrap; }
.stale-bar label { color: #a78bfa; font-size: 13px; margin: 0; }
.stale-bar input[type="number"] { width: 70px; padding: 6px; }
</style>
</head>
<body>
<header>
<h1>📻 Pogoda Radio</h1>
<button class="nav-btn active" onclick="switchTab('radio')">Радио</button>
<button class="nav-btn" onclick="switchTab('sensors')">📡 Датчики</button>
</header>

<!-- RADIO TAB -->
<div id="radio-tab">
<h2>Добавить / изменить станцию</h2>
<div class="form-group">
<label for="name">Название станции</label>
<input type="text" id="name" placeholder="Например, SomaFM" maxlength="64" autocomplete="off">
</div>
<div class="form-group">
<label for="url">URL потока</label>
<input type="url" id="url" placeholder="https://..." maxlength="256" autocomplete="off">
<div class="hint">MP3 / AAC stream URL.</div>
</div>
<button id="submit-btn" class="action-btn" onclick="submitForm()">Добавить станцию</button>
<button id="cancel-btn" class="ghost hidden" onclick="cancelEdit()">Отмена</button>
<div id="status" class="status"></div>
<h2>Список станций (<span id="count">0</span>)</h2>
<ul id="stations-list"><li class="empty">Загрузка...</li></ul>
<h2>Эквалайзер</h2>
<div class="eq-container">
<div class="eq-band"><label>100 Hz</label><input type="range" min="-12" max="12" step="0.5" value="0" data-band="0" oninput="onEqInput(this)"><span class="eq-val">0.0 dB</span></div>
<div class="eq-band"><label>400 Hz</label><input type="range" min="-12" max="12" step="0.5" value="0" data-band="1" oninput="onEqInput(this)"><span class="eq-val">0.0 dB</span></div>
<div class="eq-band"><label>1 kHz</label><input type="range" min="-12" max="12" step="0.5" value="0" data-band="2" oninput="onEqInput(this)"><span class="eq-val">0.0 dB</span></div>
<div class="eq-band"><label>3 kHz</label><input type="range" min="-12" max="12" step="0.5" value="0" data-band="3" oninput="onEqInput(this)"><span class="eq-val">0.0 dB</span></div>
<div class="eq-band"><label>8 kHz</label><input type="range" min="-12" max="12" step="0.5" value="0" data-band="4" oninput="onEqInput(this)"><span class="eq-val">0.0 dB</span></div>
<button class="ghost" onclick="resetEq()">Сбросить EQ</button>
</div>
</div>

<!-- SENSORS TAB -->
<div id="sensors-tab" class="hidden">
<div style="margin-bottom:10px;font-size:12px;color:#888;">Последнее обновление: <span id="last-update">--:--:--</span></div>
<h2>📡 Управление датчиками</h2>
<div style="margin-bottom: 15px;">
<button onclick="togglePairing()" id="pair-btn" class="action-btn" style="background:#4CAF50;">🔄 Включить режим сопряжения</button>
<button onclick="loadSensors()" class="ghost">🔄 Обновить</button>
</div>
<div class="stale-bar">
  <label for="stale-threshold">Порог "потерян" (мин):</label>
  <input type="number" id="stale-threshold" value="30" min="5" max="1440">
  <button onclick="deleteStale()" class="danger">🗑️ Удалить потерянные</button>
</div>
<table class="sensor-table">
<thead><tr><th>ID</th><th>Имя</th><th>MAC</th><th>T °C</th><th>H %</th><th>Давл. мм</th><th>Батарея</th><th>Действия</th></tr></thead>
<tbody id="sensor-tbody"><tr><td colspan="8" class="empty">Загрузка данных...</td></tr></tbody>
</table>
</div>

<script>
function showNotification(msg) {
    let n = document.getElementById('notification');
    if (!n) {
        n = document.createElement('div');
        n.id = 'notification';
        n.style.cssText = 'position:fixed;top:20px;right:20px;background:#064E3B;color:#6EE7B7;padding:12px 20px;border-radius:8px;font-size:14px;z-index:9999;opacity:0;transition:opacity 0.3s;';
        document.body.appendChild(n);
    }
    n.textContent = msg;
    n.style.opacity = '1';
    setTimeout(() => { n.style.opacity = '0'; }, 2000);
}
let currentTab = 'radio';
let isPairing = false;
let sensorInterval;

function switchTab(tab) {
currentTab = tab;
document.getElementById('radio-tab').classList.toggle('hidden', tab !== 'radio');
document.getElementById('sensors-tab').classList.toggle('hidden', tab !== 'sensors');
document.querySelectorAll('.nav-btn').forEach(b => b.classList.remove('active'));
event.target.classList.add('active');
if (tab === 'sensors') { 
    loadSensors(); 
    if(!sensorInterval) sensorInterval = setInterval(function(){ 
        var ae=document.activeElement; 
        if(ae && ae.classList && ae.classList.contains('sensor-input')) return; 
        loadSensors(); 
    }, 10000); 
} else { 
    clearInterval(sensorInterval); 
    sensorInterval = null; 
}
}

/* --- Stations Logic --- */
const statusEl = document.getElementById('status');
const listEl = document.getElementById('stations-list');
const countEl = document.getElementById('count');
const nameEl = document.getElementById('name');
const urlEl = document.getElementById('url');
const submitBtn = document.getElementById('submit-btn');
const cancelBtn = document.getElementById('cancel-btn');
let editingId = -1; let selectedIdx = -1; let stationsCache = [];

function showStatus(msg, isError) { statusEl.textContent = msg; statusEl.className = 'status ' + (isError ? 'error' : 'success'); setTimeout(() => { statusEl.className = 'status'; }, 3500); }
function esc(t) { const d = document.createElement('div'); d.textContent = t; return d.innerHTML; }
async function loadStations() { try { const r = await fetch('/api/stations'); const data = await r.json(); stationsCache = data; countEl.textContent = data.length; listEl.innerHTML = data.map((st, idx) => `<li><div class="station-info"><div class="station-name">${esc(st.name)}</div><div class="station-url">${esc(st.url)}</div></div><div class="row-actions"><button class="edit" onclick="editStation(${st.id})">✎</button><button class="danger" onclick="delStation(${st.id})">✕</button></div></li>`).join(''); } catch(e){} }
function editStation(id) { const st = stationsCache.find(s => s.id === id); if(!st) return; editingId = id; nameEl.value = st.name; urlEl.value = st.url; submitBtn.textContent = 'Сохранить'; cancelBtn.classList.remove('hidden'); }
function cancelEdit() { editingId = -1; nameEl.value = ''; urlEl.value = ''; submitBtn.textContent = 'Добавить станцию'; cancelBtn.classList.add('hidden'); }
async function submitForm() { const name = nameEl.value.trim(); const url = urlEl.value.trim(); if (!name || !url) return; const body = JSON.stringify(editingId >= 0 ? {id:editingId, name, url} : {name, url}); await fetch('/api/stations', { method: editingId >= 0 ? 'PUT' : 'POST', headers:{'Content-Type':'application/json'}, body }); cancelEdit(); loadStations(); }
async function delStation(id) { if(!confirm('Удалить?')) return; await fetch('/api/stations?id='+id, {method:'DELETE'}); loadStations(); }

/* --- Sensors Logic --- */
function togglePairing() {
const btn = document.getElementById('pair-btn');
fetch('/api/sensors/pairing', { method:'POST', headers:{'Content-Type':'application/json'}, body: JSON.stringify({enable:!isPairing}) }).then(r=>r.json()).then(d=>{
if(d.status==='ok') { isPairing=!isPairing; btn.innerText = isPairing?"⏳ Сопряжение (60с)":"🔄 Включить режим сопряжения"; btn.style.background = isPairing?"#ff9800":"#4CAF50"; }
});
}

function setInterval(id, interval) {
    fetch('/api/sensors/interval', {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id:id,interval:parseInt(interval)})}).then(r=>r.json()).then(d=>{
        if(d.status==='ok') alert('Интервал изменён на ' + interval + ' сек (применится при следующем сеансе)');
    });
}

function loadSensors() {
let now = new Date();
let timeStr = now.toLocaleTimeString('ru-RU');
let lu = document.getElementById('last-update');
if (lu) lu.textContent = timeStr;
let threshold = parseInt(document.getElementById('stale-threshold').value) || 30;
fetch('/api/sensors').then(r=>r.json()).then(data => {
const tbody = document.getElementById('sensor-tbody');
if(!data.length) { tbody.innerHTML='<tr><td colspan="8" class="empty">Нет зарегистрированных датчиков</td></tr>'; return; }
tbody.innerHTML = data.map(s => {
let batColor = s.bat > 3.0 ? '#4CAF50' : (s.bat > 2.75 ? '#FFC107' : '#F44336');
let age_s = s.age_s || 0;
let ageText = age_s < 60 ? Math.floor(age_s) + ' сек назад' : (age_s < 3600 ? Math.floor(age_s / 60) + ' мин назад' : (age_s < 86400 ? Math.floor(age_s / 3600) + ' ч назад' : Math.floor(age_s / 86400) + ' дн назад'));
let threshold_s = threshold * 60;
let rowColor = age_s < threshold_s * 0.5 ? '#1a3a1a' : (age_s < threshold_s ? '#3a3a1a' : '#3a1a1a');

return `<tr style="background:${rowColor};"><td>${s.id}</td><td><input class="sensor-input" value="${s.name}" id="n-${s.id}" onkeydown="if(event.key=='Enter'){rename(${s.id});}"></td><td style="font-family:monospace;font-size:12px">${s.mac}<br><small style="color:#888;">${ageText}</small></td><td>${s.temp.toFixed(1)}</td><td>${s.hum.toFixed(1)}</td><td>${s.press.toFixed(1)}</td><td style="color:${batColor};font-weight:bold">${s.bat.toFixed(2)}V</td><td><select onchange="setInterval(${s.id}, this.value)" style="background:#141020;color:white;border:1px solid #3a2a5a;padding:4px;border-radius:4px;font-size:12px;"><option value="60" ${s.interval_s===60?'selected':''}>1 мин</option><option value="300" ${s.interval_s===300?'selected':''}>5 мин</option><option value="900" ${s.interval_s===900?'selected':''}>15 мин</option><option value="1800" ${s.interval_s===1800?'selected':''}>30 мин</option><option value="3600" ${s.interval_s===3600?'selected':''}>60 мин</option></select> <button class="edit" onclick="rename(${s.id})">💾</button> <button class="danger" onclick="del(${s.id})">🗑️</button></td></tr>`;
}).join('');
});
}

function rename(id) { fetch('/api/sensors/rename', {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id:id,name:document.getElementById('n-'+id).value})}).then(r=>r.json()).then(d=>{if(d.status==='ok'){ showNotification('Сохранено!'); loadSensors(); }}); }
function del(id) { if(!confirm('Удалить датчик?')) return; fetch('/api/sensors/delete',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({id:id})}).then(r=>r.json()).then(d=>{if(d.status==='ok') loadSensors();}); }

function deleteStale() {
let threshold = parseInt(document.getElementById('stale-threshold').value) || 30;
if(!confirm('Удалить датчики, от которых не было данных больше ' + threshold + ' мин?')) return;
fetch('/api/sensors/delete_stale', {method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({min:threshold})}).then(r=>r.json()).then(d=>{
if(d.status==='ok') { showNotification('Удалено: ' + d.deleted); loadSensors(); }
});
}

/* --- EQ Logic --- */
function onEqInput(el) { el.nextElementSibling.textContent = parseFloat(el.value).toFixed(1)+' dB'; clearTimeout(el._t); el._t=setTimeout(()=>{fetch('/api/eq',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify({band:el.dataset.band,gain:el.value})});},80); }
function resetEq() { document.querySelectorAll('.eq-band input').forEach(el=>{el.value=0; el.dispatchEvent(new Event('input'));}); }

/* Init */
loadStations();
fetch('/api/eq').then(r=>r.json()).then(d=>{document.querySelectorAll('.eq-band input').forEach((el,i)=>{el.value=d.bands[i];el.nextElementSibling.textContent=parseFloat(d.bands[i]).toFixed(1)+' dB';});});
</script>
</body>
</html>
)rawliteral";

/* ============================================================
* Station handlers
* ============================================================ */
static void refresh_ui_async(void *arg) { (void)arg; ui_radio_refresh_list(); }

static esp_err_t root_get_handler(httpd_req_t *req) {
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, HTML_PAGE, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_stations_get_handler(httpd_req_t *req) {
    int count = station_store_get_count();
    cJSON *root = cJSON_CreateArray();
    for (int i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "id", i);
        cJSON_AddStringToObject(item, "name", station_store_get_name(i) ?: "");
        cJSON_AddStringToObject(item, "url", station_store_get_url(i) ?: "");
        cJSON_AddItemToArray(root, item);
    }
    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    esp_err_t r = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return r;
}

static esp_err_t api_stations_post_handler(httpd_req_t *req) {
    char buf[512]; int ret = httpd_req_recv(req, buf, sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root = cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *n = cJSON_GetObjectItem(root,"name"); cJSON *u = cJSON_GetObjectItem(root,"url");
    if(n && u) station_store_add(n->valuestring, u->valuestring);
    cJSON_Delete(root); lv_async_call(refresh_ui_async, NULL);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}"); return ESP_OK;
}

static esp_err_t api_stations_put_handler(httpd_req_t *req) {
    char buf[512]; int ret = httpd_req_recv(req, buf, sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root = cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *id = cJSON_GetObjectItem(root,"id"); cJSON *n = cJSON_GetObjectItem(root,"name"); cJSON *u = cJSON_GetObjectItem(root,"url");
    if(id && n && u) station_store_update((int)id->valuedouble, n->valuestring, u->valuestring);
    cJSON_Delete(root); lv_async_call(refresh_ui_async, NULL);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}"); return ESP_OK;
}

static esp_err_t api_stations_delete_handler(httpd_req_t *req) {
    char qs[64]; if(httpd_req_get_url_query_str(req, qs, sizeof(qs))!=ESP_OK) return ESP_FAIL;
    char id_s[16]; if(httpd_query_key_value(qs,"id",id_s,sizeof(id_s))!=ESP_OK) return ESP_FAIL;
    station_store_remove(atoi(id_s)); lv_async_call(refresh_ui_async, NULL);
    httpd_resp_sendstr(req, "{\"status\":\"ok\"}"); return ESP_OK;
}

/* ============================================================
* EQ handlers
* ============================================================ */
static esp_err_t api_eq_get_handler(httpd_req_t *req) {
    float g[5]={0}; for(int i=0;i<5;i++) audio_player_get_eq_band(i,&g[i]);
    char buf[160]; snprintf(buf,sizeof(buf),"{\"bands\":[%.2f,%.2f,%.2f,%.2f,%.2f]}",g[0],g[1],g[2],g[3],g[4]);
    httpd_resp_set_type(req,"application/json"); return httpd_resp_send(req,buf,HTTPD_RESP_USE_STRLEN);
}

static esp_err_t api_eq_post_handler(httpd_req_t *req) {
    char buf[128]; int ret=httpd_req_recv(req,buf,sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root=cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *b=cJSON_GetObjectItem(root,"band"); cJSON *g=cJSON_GetObjectItem(root,"gain");
    if(b&&g) audio_player_set_eq_band((int)b->valuedouble,(float)g->valuedouble);
    cJSON_Delete(root); httpd_resp_sendstr(req,"{\"status\":\"ok\"}"); return ESP_OK;
}

/* ============================================================
* Sensor API Handlers
* ============================================================ */
static esp_err_t api_get_sensors_handler(httpd_req_t *req) {
    sensor_state_t sensors[MAX_SENSORS];
    int count = sensor_manager_get_all(sensors);
    cJSON *root = cJSON_CreateArray();
    uint32_t now_ticks = xTaskGetTickCount();
    for (int i = 0; i < count; i++) {
        cJSON *item = cJSON_CreateObject();
        cJSON_AddNumberToObject(item, "id", sensors[i].id);
        char mac_str[18];
        snprintf(mac_str, sizeof(mac_str), "%02X:%02X:%02X:%02X:%02X:%02X",
                 sensors[i].mac[0], sensors[i].mac[1], sensors[i].mac[2],
                 sensors[i].mac[3], sensors[i].mac[4], sensors[i].mac[5]);
        cJSON_AddStringToObject(item, "mac", mac_str);
        cJSON_AddStringToObject(item, "name", sensors[i].name);
        cJSON_AddNumberToObject(item, "temp", sensors[i].temp_aht);
        cJSON_AddNumberToObject(item, "hum", sensors[i].humidity);
        cJSON_AddNumberToObject(item, "press", sensors[i].press_mmhg);
        cJSON_AddNumberToObject(item, "bat", sensors[i].vbat);
        cJSON_AddNumberToObject(item, "flags", sensors[i].flags);
        cJSON_AddNumberToObject(item, "last_seen", sensors[i].last_seen);
        
        uint32_t age_ticks = now_ticks - sensors[i].last_seen;
        float age_s = (float)age_ticks / configTICK_RATE_HZ;
        cJSON_AddNumberToObject(item, "age_s", age_s);
        
        cJSON_AddNumberToObject(item, "interval_s", sensors[i].pending_interval_s > 0 ? sensors[i].pending_interval_s : 900);
        
        cJSON_AddItemToArray(root, item);
    }
    char *json_str = cJSON_PrintUnformatted(root);
    httpd_resp_set_type(req, "application/json");
    httpd_resp_sendstr(req, json_str);
    free(json_str); cJSON_Delete(root);
    return ESP_OK;
}

static esp_err_t api_rename_sensor_handler(httpd_req_t *req) {
    char buf[256]; int ret=httpd_req_recv(req,buf,sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root=cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *id=cJSON_GetObjectItem(root,"id"); cJSON *name=cJSON_GetObjectItem(root,"name");
    if(id&&name) sensor_manager_rename((uint8_t)id->valueint, name->valuestring);
    cJSON_Delete(root); httpd_resp_sendstr(req,"{\"status\":\"ok\"}"); return ESP_OK;
}

static esp_err_t api_delete_sensor_handler(httpd_req_t *req) {
    char buf[64]; int ret=httpd_req_recv(req,buf,sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root=cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *id=cJSON_GetObjectItem(root,"id");
    if(id) { 
        uint8_t did=(uint8_t)id->valueint; 
        sensor_state_t st[MAX_SENSORS]; int nc=sensor_manager_get_all(st); 
        for(int i=0;i<nc;i++){ 
            if(st[i].id==did){ sensor_receiver_send_reset(st[i].mac); break; } 
        } 
        sensor_manager_delete(did); 
    }
    cJSON_Delete(root); httpd_resp_sendstr(req,"{\"status\":\"ok\"}"); return ESP_OK;
}

static esp_err_t api_pairing_handler(httpd_req_t *req) {
    char buf[64]; int ret=httpd_req_recv(req,buf,sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root=cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *en=cJSON_GetObjectItem(root,"enable");
    if(en) sensor_manager_enable_pairing(en->valueint != 0);
    cJSON_Delete(root); httpd_resp_sendstr(req,"{\"status\":\"ok\"}"); return ESP_OK;
}

static esp_err_t api_set_interval_handler(httpd_req_t *req) {
    char buf[64]; int ret=httpd_req_recv(req,buf,sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root=cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *id=cJSON_GetObjectItem(root,"id"); cJSON *interval=cJSON_GetObjectItem(root,"interval");
    if(id && interval) {
        uint8_t did=(uint8_t)id->valueint; 
        uint16_t new_int=(uint16_t)interval->valueint;
        sensor_manager_set_pending_interval(did, new_int);
    }
    cJSON_Delete(root); httpd_resp_sendstr(req,"{\"status\":\"ok\"}"); return ESP_OK;
}

static esp_err_t api_delete_stale_handler(httpd_req_t *req) {
    char buf[64]; int ret=httpd_req_recv(req,buf,sizeof(buf)-1); if(ret<=0) return ESP_FAIL; buf[ret]='\0';
    cJSON *root=cJSON_Parse(buf); if(!root) return ESP_FAIL;
    cJSON *min=cJSON_GetObjectItem(root,"min");
    if(min) {
        float threshold_s = (float)min->valuedouble * 60.0f;
        sensor_state_t sensors[MAX_SENSORS];
        int count = sensor_manager_get_all(sensors);
        uint32_t now_ticks = xTaskGetTickCount();
        int deleted = 0;
        for (int i = 0; i < count; i++) {
            uint32_t age_ticks = now_ticks - sensors[i].last_seen;
            float age_s = (float)age_ticks / configTICK_RATE_HZ;
            if (age_s > threshold_s) {
                sensor_receiver_send_reset(sensors[i].mac);
                sensor_manager_delete(sensors[i].id);
                deleted++;
            }
        }
        char resp[64];
        snprintf(resp, sizeof(resp), "{\"status\":\"ok\",\"deleted\":%d}", deleted);
        httpd_resp_sendstr(req, resp);
    } else {
        httpd_resp_sendstr(req, "{\"status\":\"error\"}");
    }
    cJSON_Delete(root);
    return ESP_OK;
}

/* ============================================================
* Start / Stop
* ============================================================ */
esp_err_t web_server_start(void) {
    if (s_server) return ESP_OK;
    station_store_init();
    httpd_config_t config = HTTPD_DEFAULT_CONFIG();
    config.lru_purge_enable = true;
    config.max_uri_handlers = 16;
    config.stack_size = 6144;
    if (httpd_start(&s_server, &config) != ESP_OK) { s_server = NULL; return ESP_FAIL; }

    httpd_uri_t u_root = { .uri="/", .method=HTTP_GET, .handler=root_get_handler };
    httpd_uri_t u_api_get = { .uri="/api/stations", .method=HTTP_GET, .handler=api_stations_get_handler };
    httpd_uri_t u_api_post = { .uri="/api/stations", .method=HTTP_POST, .handler=api_stations_post_handler };
    httpd_uri_t u_api_put = { .uri="/api/stations", .method=HTTP_PUT, .handler=api_stations_put_handler };
    httpd_uri_t u_api_del = { .uri="/api/stations", .method=HTTP_DELETE, .handler=api_stations_delete_handler };
    httpd_uri_t u_eq_g = { .uri="/api/eq", .method=HTTP_GET, .handler=api_eq_get_handler };
    httpd_uri_t u_eq_p = { .uri="/api/eq", .method=HTTP_POST, .handler=api_eq_post_handler };
    
    httpd_uri_t u_sens_get = { .uri="/api/sensors", .method=HTTP_GET, .handler=api_get_sensors_handler };
    httpd_uri_t u_sens_ren = { .uri="/api/sensors/rename", .method=HTTP_POST, .handler=api_rename_sensor_handler };
    httpd_uri_t u_sens_del = { .uri="/api/sensors/delete", .method=HTTP_POST, .handler=api_delete_sensor_handler };
    httpd_uri_t u_sens_pair = { .uri="/api/sensors/pairing", .method=HTTP_POST, .handler=api_pairing_handler };
    httpd_uri_t u_sens_interval = { .uri="/api/sensors/interval", .method=HTTP_POST, .handler=api_set_interval_handler };
    httpd_uri_t u_sens_stale = { .uri="/api/sensors/delete_stale", .method=HTTP_POST, .handler=api_delete_stale_handler };

    httpd_register_uri_handler(s_server, &u_root);
    httpd_register_uri_handler(s_server, &u_api_get);
    httpd_register_uri_handler(s_server, &u_api_post);
    httpd_register_uri_handler(s_server, &u_api_put);
    httpd_register_uri_handler(s_server, &u_api_del);
    httpd_register_uri_handler(s_server, &u_eq_g);
    httpd_register_uri_handler(s_server, &u_eq_p);
    httpd_register_uri_handler(s_server, &u_sens_get);
    httpd_register_uri_handler(s_server, &u_sens_ren);
    httpd_register_uri_handler(s_server, &u_sens_del);
    httpd_register_uri_handler(s_server, &u_sens_pair);
    httpd_register_uri_handler(s_server, &u_sens_interval);
    httpd_register_uri_handler(s_server, &u_sens_stale);

    ESP_LOGI(TAG, "HTTP server ready.");
    return ESP_OK;
}

void web_server_stop(void) {
    if (s_server) { httpd_stop(s_server); s_server = NULL; }
}