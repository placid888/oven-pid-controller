/**
 * @file net_server.c
 * @brief Wi-Fi STA/AP 配網、SNTP 台灣校時、Port 80 HTTP REST + WebSocket + OTA + UDP 自動探索實作
 */

#include "net_server.h"
#include "app_state.h"
#include "boot_anim.h"
#include "mqtt_cloud.h"

#include <stdio.h>
#include <string.h>
#include <time.h>
#include <sys/time.h>

#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "freertos/event_groups.h"
#include "esp_log.h"
#include "esp_wifi.h"
#include "esp_event.h"
#include "esp_netif.h"
#include "esp_netif_sntp.h"
#include "esp_http_server.h"
#include "esp_ota_ops.h"
#include "esp_system.h"
#include "esp_app_desc.h"
#include "nvs.h"
#include "cJSON.h"
#include "lwip/sockets.h"

static const char *TAG = "NET_SERVER";

#define WIFI_NVS_NS         "wifi_cfg"
#define WIFI_NVS_SSID       "ssid"
#define WIFI_NVS_PASS       "pass"
#define SOFTAP_SSID         "OvenPID-Setup"
#define UDP_DISCOVER_PORT   4210
#define MAX_WS_CLIENTS      4
#define RECIPE_IMG_PATH     "/storage/recipe_img.bin"
#define RECIPE_IMG_BYTES    (80 * 80 * 2)

static httpd_handle_t s_httpd = NULL;
static char s_ip_str[32] = "AP:192.168.4.1";
static bool s_sta_connected = false;
static bool s_ap_active = false;
static int s_retry_cnt = 0;
static int s_ws_fds[MAX_WS_CLIENTS] = {-1, -1, -1, -1};

/* 內建手機瀏覽器管理介面（支援即時狀態、OTA 無線更新與 Wi-Fi 配網） */
static const char s_index_html[] =
    "<!DOCTYPE html><html lang='zh-TW'><head><meta charset='UTF-8'>"
    "<meta name='viewport' content='width=device-width,initial-scale=1'>"
    "<title>雙 PID 智慧烤箱管理</title>"
    "<style>body{background:#080d16;color:#f0f8ff;font-family:sans-serif;margin:16px}"
    ".card{background:#121c2c;border:1px solid #243e5c;border-radius:10px;padding:14px;margin-bottom:14px}"
    "h2{color:#00e1ff;margin:0 0 10px}input,button{width:100%;padding:10px;margin:6px 0;border-radius:6px;border:1px solid #243e5c;box-sizing:border-box}"
    "input{background:#080d16;color:#fff}button{background:#0099cc;color:#fff;font-weight:bold;cursor:pointer}"
    ".row{display:flex;gap:8px}.row button{flex:1}</style></head><body>"
    "<h2>雙加熱管 PID 智慧烤箱</h2>"
    "<div class='card'><div id='st'>讀取狀態中...</div>"
    "<div class='row'><button onclick=\"cmd({mode:'yogurt'})\">啟動優格</button>"
    "<button onclick=\"cmd({mode:'bake'})\">啟動烘焙</button>"
    "<button style='background:#cc3333' onclick=\"cmd({mode:'standby'})\">停止</button></div></div>"
    "<div class='card'><h3>無線韌體更新 (OTA .bin)</h3>"
    "<input type='file' id='fw' accept='.bin'>"
    "<button onclick='uploadOta()'>開始上傳更新</button><div id='otaMsg'></div></div>"
    "<div class='card'><h3>Wi-Fi 設定</h3>"
    "<input id='ssid' placeholder='Wi-Fi 名稱 (SSID)'>"
    "<input id='pass' type='password' placeholder='Wi-Fi 密碼'>"
    "<button onclick='saveWifi()'>儲存並連線</button><div id='wifiMsg'></div></div>"
    "<script>"
    "async function refresh(){try{let r=await fetch('/api/status');let d=await r.json();"
    "document.getElementById('st').innerHTML=`模式: <b>${d.mode}</b> | 上火: <b>${d.top_temp.toFixed(1)}°C</b> (目標 ${d.top_target}°C) | 下火: <b>${d.bot_temp.toFixed(1)}°C</b> (目標 ${d.bot_target}°C)`;"
    "}catch(e){}} setInterval(refresh,1500); refresh();"
    "async function cmd(o){await fetch('/api/control',{method:'POST',headers:{'Content-Type':'application/json'},body:JSON.stringify(o)});refresh();}"
    "async function uploadOta(){let f=document.getElementById('fw').files[0];if(!f)return;"
    "document.getElementById('otaMsg').innerText='上傳中，請勿斷電...';"
    "let r=await fetch('/api/ota',{method:'POST',body:f});document.getElementById('otaMsg').innerText=await r.text();}"
    "async function saveWifi(){let r=await fetch('/api/wifi',{method:'POST',headers:{'Content-Type':'application/json'},"
    "body:JSON.stringify({ssid:document.getElementById('ssid').value,pass:document.getElementById('pass').value})});"
    "document.getElementById('wifiMsg').innerText=await r.text();}"
    "</script></body></html>";

/* ==================== JSON 狀態組裝 ==================== */
static char *build_status_json(void)
{
    oven_state_t st;
    app_state_get_snapshot(&st);

    cJSON *root = cJSON_CreateObject();
    const char *mode_str = "standby";
    if (st.mode == OVEN_MODE_YOGURT) mode_str = "yogurt";
    else if (st.mode == OVEN_MODE_BAKE) mode_str = "bake";
    else if (st.mode == OVEN_MODE_FAULT) mode_str = "fault";

    cJSON_AddStringToObject(root, "mode", mode_str);
    cJSON_AddStringToObject(root, "mode_zh", oven_mode_to_zh(st.mode));
    cJSON_AddNumberToObject(root, "fault", (int)st.fault);
    cJSON_AddStringToObject(root, "fault_zh", oven_fault_to_zh(st.fault));
    cJSON_AddBoolToObject(root, "sim_mode", st.sim_mode);

    cJSON_AddNumberToObject(root, "top_temp", (double)((int)(st.top_temp * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(root, "bot_temp", (double)((int)(st.bot_temp * 10.0f)) / 10.0);
    cJSON_AddNumberToObject(root, "top_target", (double)st.top_target);
    cJSON_AddNumberToObject(root, "bot_target", (double)st.bot_target);
    cJSON_AddNumberToObject(root, "top_output_pct", (double)((int)st.top_output_pct));
    cJSON_AddNumberToObject(root, "bot_output_pct", (double)((int)st.bot_output_pct));
    cJSON_AddBoolToObject(root, "top_ssr", st.top_ssr_on);
    cJSON_AddBoolToObject(root, "bot_ssr", st.bot_ssr_on);

    cJSON_AddBoolToObject(root, "relay_main", st.relay_main_on);
    cJSON_AddBoolToObject(root, "relay_light", st.relay_light_on);
    cJSON_AddBoolToObject(root, "relay_fan", st.relay_fan_on);
    cJSON_AddBoolToObject(root, "yogurt_bulb_assist", st.yogurt_bulb_assist);

    cJSON_AddNumberToObject(root, "sched_state", (int)st.sched.state);
    cJSON_AddNumberToObject(root, "sched_delay_sec", (double)st.sched.delay_remain_sec);
    cJSON_AddNumberToObject(root, "sched_run_sec", (double)st.sched.run_remain_sec);
    cJSON_AddStringToObject(root, "recipe_name", st.recipe_name);

    cJSON_AddStringToObject(root, "net", s_ip_str);
    cJSON_AddBoolToObject(root, "time_synced", net_server_is_time_synced());
    cJSON_AddBoolToObject(root, "mqtt_connected", mqtt_cloud_is_connected());
    char mq_host[96] = {0}, mq_id[32] = {0};
    mqtt_cloud_get_info(mq_host, sizeof(mq_host), mq_id, sizeof(mq_id));
    cJSON_AddStringToObject(root, "mqtt_host", mq_host);
    cJSON_AddStringToObject(root, "mqtt_dev_id", mq_id);

    const esp_app_desc_t *desc = esp_app_get_description();
    cJSON_AddStringToObject(root, "fw_version", desc ? desc->version : "unknown");

    char *out = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    return out;
}

/* ==================== HTTP REST & OTA Handlers ==================== */
static esp_err_t handle_index(httpd_req_t *req)
{
    httpd_resp_set_type(req, "text/html; charset=utf-8");
    return httpd_resp_send(req, s_index_html, HTTPD_RESP_USE_STRLEN);
}

static esp_err_t handle_status(httpd_req_t *req)
{
    char *json = build_status_json();
    if (json == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return ret;
}

static esp_err_t handle_history(httpd_req_t *req)
{
    oven_state_t st;
    app_state_get_snapshot(&st);

    cJSON *root = cJSON_CreateObject();
    cJSON *arr_top = cJSON_AddArrayToObject(root, "top");
    cJSON *arr_bot = cJSON_AddArrayToObject(root, "bot");

    uint16_t start = (st.history_count < OVEN_HISTORY_LEN) ? 0 : st.history_head;
    for (uint16_t i = 0; i < st.history_count; i++) {
        uint16_t idx = (uint16_t)((start + i) % OVEN_HISTORY_LEN);
        cJSON_AddItemToArray(arr_top, cJSON_CreateNumber((double)((int)(st.history_top[idx] * 10.0f)) / 10.0));
        cJSON_AddItemToArray(arr_bot, cJSON_CreateNumber((double)((int)(st.history_bot[idx] * 10.0f)) / 10.0));
    }

    char *json = cJSON_PrintUnformatted(root);
    cJSON_Delete(root);
    if (json == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    }
    httpd_resp_set_type(req, "application/json");
    esp_err_t ret = httpd_resp_send(req, json, HTTPD_RESP_USE_STRLEN);
    free(json);
    return ret;
}

static esp_err_t read_json_body(httpd_req_t *req, cJSON **out_json)
{
    if (req->content_len <= 0 || req->content_len > 1024) {
        return ESP_ERR_INVALID_SIZE;
    }
    char *buf = malloc((size_t)req->content_len + 1);
    if (buf == NULL) {
        return ESP_ERR_NO_MEM;
    }
    int recv = httpd_req_recv(req, buf, req->content_len);
    if (recv <= 0) {
        free(buf);
        return ESP_FAIL;
    }
    buf[recv] = '\0';
    *out_json = cJSON_Parse(buf);
    free(buf);
    return (*out_json != NULL) ? ESP_OK : ESP_ERR_INVALID_ARG;
}

static esp_err_t handle_control(httpd_req_t *req)
{
    cJSON *root = NULL;
    if (read_json_body(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    cJSON *j_mode = cJSON_GetObjectItem(root, "mode");
    if (cJSON_IsString(j_mode)) {
        oven_cmd_t c = { .type = CMD_SET_MODE, .mode_val = OVEN_MODE_STANDBY };
        if (strcmp(j_mode->valuestring, "yogurt") == 0) c.mode_val = OVEN_MODE_YOGURT;
        else if (strcmp(j_mode->valuestring, "bake") == 0) c.mode_val = OVEN_MODE_BAKE;
        app_state_send_cmd(&c);
    }

    cJSON *j_top = cJSON_GetObjectItem(root, "top_target");
    if (cJSON_IsNumber(j_top)) {
        oven_cmd_t c = { .type = CMD_SET_TOP_TARGET, .float_val = (float)j_top->valuedouble };
        app_state_send_cmd(&c);
    }

    cJSON *j_bot = cJSON_GetObjectItem(root, "bot_target");
    if (cJSON_IsNumber(j_bot)) {
        oven_cmd_t c = { .type = CMD_SET_BOT_TARGET, .float_val = (float)j_bot->valuedouble };
        app_state_send_cmd(&c);
    }

    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "toggle_light"))) {
        oven_cmd_t c = { .type = CMD_TOGGLE_LIGHT };
        app_state_send_cmd(&c);
    }
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "toggle_fan"))) {
        oven_cmd_t c = { .type = CMD_TOGGLE_FAN };
        app_state_send_cmd(&c);
    }
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "toggle_bulb_assist"))) {
        oven_cmd_t c = { .type = CMD_TOGGLE_BULB_ASSIST };
        app_state_send_cmd(&c);
    }
    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "clear_fault"))) {
        oven_cmd_t c = { .type = CMD_CLEAR_FAULT };
        app_state_send_cmd(&c);
    }

    /* 一鍵套用食譜指令 */
    cJSON *j_rec = cJSON_GetObjectItem(root, "recipe");
    if (cJSON_IsObject(j_rec)) {
        oven_cmd_t c = { .type = CMD_APPLY_RECIPE, .mode_val = OVEN_MODE_BAKE };
        cJSON *rm = cJSON_GetObjectItem(j_rec, "mode");
        if (cJSON_IsString(rm) && strcmp(rm->valuestring, "yogurt") == 0) {
            c.mode_val = OVEN_MODE_YOGURT;
        }
        cJSON *rn = cJSON_GetObjectItem(j_rec, "name");
        if (cJSON_IsString(rn)) {
            snprintf(c.text, sizeof(c.text), "%s", rn->valuestring);
        }
        cJSON *rt = cJSON_GetObjectItem(j_rec, "top_target");
        cJSON *rb = cJSON_GetObjectItem(j_rec, "bot_target");
        cJSON *rr = cJSON_GetObjectItem(j_rec, "run_sec");
        cJSON *rf = cJSON_GetObjectItem(j_rec, "fan");
        c.float_val = cJSON_IsNumber(rt) ? (float)rt->valuedouble : 180.0f;
        c.float_val2 = cJSON_IsNumber(rb) ? (float)rb->valuedouble : 180.0f;
        c.run_sec = cJSON_IsNumber(rr) ? (uint32_t)rr->valuedouble : 0;
        c.bool_val = cJSON_IsTrue(rf);
        app_state_send_cmd(&c);
    }

    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t handle_schedule(httpd_req_t *req)
{
    cJSON *root = NULL;
    if (read_json_body(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    if (cJSON_IsTrue(cJSON_GetObjectItem(root, "cancel"))) {
        oven_cmd_t c = { .type = CMD_CANCEL_SCHEDULE };
        app_state_send_cmd(&c);
    } else {
        oven_cmd_t c = { .type = CMD_SET_SCHEDULE, .mode_val = OVEN_MODE_YOGURT };
        cJSON *j_mode = cJSON_GetObjectItem(root, "mode");
        if (cJSON_IsString(j_mode) && strcmp(j_mode->valuestring, "bake") == 0) {
            c.mode_val = OVEN_MODE_BAKE;
        }
        cJSON *j_delay = cJSON_GetObjectItem(root, "delay_sec");
        cJSON *j_run = cJSON_GetObjectItem(root, "run_sec");
        if (cJSON_IsNumber(j_delay) && j_delay->valuedouble >= 0) {
            c.delay_sec = (uint32_t)j_delay->valuedouble;
        }
        if (cJSON_IsNumber(j_run) && j_run->valuedouble >= 0) {
            c.run_sec = (uint32_t)j_run->valuedouble;
        }

        /* 若已 SNTP 校時且傳入 start_hour / start_min，自動換算為延遲秒數 */
        cJSON *j_hr = cJSON_GetObjectItem(root, "start_hour");
        cJSON *j_min = cJSON_GetObjectItem(root, "start_min");
        if (cJSON_IsNumber(j_hr) && cJSON_IsNumber(j_min) && net_server_is_time_synced()) {
            time_t now = 0;
            struct tm ti = {0};
            time(&now);
            localtime_r(&now, &ti);
            int now_sec = ti.tm_hour * 3600 + ti.tm_min * 60 + ti.tm_sec;
            int tgt_sec = ((int)j_hr->valueint % 24) * 3600 + ((int)j_min->valueint % 60) * 60;
            int diff = tgt_sec - now_sec;
            if (diff < 0) diff += 86400;
            c.delay_sec = (uint32_t)diff;
        }
        app_state_send_cmd(&c);
    }

    cJSON_Delete(root);
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static esp_err_t handle_wifi_save(httpd_req_t *req)
{
    cJSON *root = NULL;
    if (read_json_body(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    cJSON *j_ssid = cJSON_GetObjectItem(root, "ssid");
    cJSON *j_pass = cJSON_GetObjectItem(root, "pass");
    if (!cJSON_IsString(j_ssid) || strlen(j_ssid->valuestring) == 0) {
        cJSON_Delete(root);
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "SSID required");
    }

    const char *pass = cJSON_IsString(j_pass) ? j_pass->valuestring : "";
    esp_err_t ret = net_server_save_and_connect(j_ssid->valuestring, pass);
    cJSON_Delete(root);

    if (ret != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Save Wi-Fi failed");
    }
    return httpd_resp_sendstr(req, "Wi-Fi 已儲存，正在嘗試連線！");
}

static esp_err_t handle_mqtt_save(httpd_req_t *req)
{
    cJSON *root = NULL;
    if (read_json_body(req, &root) != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid JSON");
    }

    cJSON *j_host = cJSON_GetObjectItem(root, "host");
    cJSON *j_port = cJSON_GetObjectItem(root, "port");
    cJSON *j_user = cJSON_GetObjectItem(root, "user");
    cJSON *j_pass = cJSON_GetObjectItem(root, "pass");
    cJSON *j_dev  = cJSON_GetObjectItem(root, "dev_id");

    const char *host = cJSON_IsString(j_host) ? j_host->valuestring : "";
    uint16_t port = cJSON_IsNumber(j_port) ? (uint16_t)j_port->valueint : 8883;
    const char *user = cJSON_IsString(j_user) ? j_user->valuestring : "";
    const char *pass = cJSON_IsString(j_pass) ? j_pass->valuestring : "";
    const char *dev  = cJSON_IsString(j_dev)  ? j_dev->valuestring  : "oven01";

    esp_err_t ret = mqtt_cloud_save_config(host, port, user, pass, dev);
    cJSON_Delete(root);

    if (ret != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Save MQTT failed");
    }
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

static void reboot_timer_task(void *arg)
{
    (void)arg;
    vTaskDelay(pdMS_TO_TICKS(1200));
    esp_restart();
}

/**
 * @brief 手機 Wi-Fi OTA 串流更新（安全寫入閒置分區，啟動失敗自動回滾）
 */
static esp_err_t handle_ota_upload(httpd_req_t *req)
{
    if (req->content_len <= 0) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Empty firmware");
    }

    /* OTA 前先強制關閉烤箱加熱，確保安全 */
    oven_cmd_t stop_cmd = { .type = CMD_SET_MODE, .mode_val = OVEN_MODE_STANDBY };
    app_state_send_cmd(&stop_cmd);

    const esp_partition_t *update_part = esp_ota_get_next_update_partition(NULL);
    if (update_part == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "No OTA partition");
    }

    esp_ota_handle_t ota_handle = 0;
    esp_err_t ret = esp_ota_begin(update_part, OTA_SIZE_UNKNOWN, &ota_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_begin 失敗: %s", esp_err_to_name(ret));
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA begin failed");
    }

    char *buf = malloc(4096);
    if (buf == NULL) {
        esp_ota_abort(ota_handle);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    }

    int remaining = req->content_len;
    while (remaining > 0) {
        int to_read = (remaining > 4096) ? 4096 : remaining;
        int n = httpd_req_recv(req, buf, to_read);
        if (n <= 0) {
            if (n == HTTPD_SOCK_ERR_TIMEOUT) {
                continue;
            }
            free(buf);
            esp_ota_abort(ota_handle);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA recv error");
        }
        ret = esp_ota_write(ota_handle, buf, (size_t)n);
        if (ret != ESP_OK) {
            free(buf);
            esp_ota_abort(ota_handle);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OTA write error");
        }
        remaining -= n;
    }
    free(buf);

    ret = esp_ota_end(ota_handle);
    if (ret != ESP_OK) {
        ESP_LOGE(TAG, "esp_ota_end 驗證失敗: %s", esp_err_to_name(ret));
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid firmware image");
    }

    ret = esp_ota_set_boot_partition(update_part);
    if (ret != ESP_OK) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Set boot partition failed");
    }

    ESP_LOGI(TAG, "OTA 更新成功！即將重開機套用新韌體");
    httpd_resp_sendstr(req, "OTA 更新成功！烤箱將於 1 秒後重啟套用新韌體。");
    xTaskCreate(reboot_timer_task, "ota_reboot", 2048, NULL, 1, NULL);
    return ESP_OK;
}

/**
 * @brief 預留：手機上傳自訂開機動畫檔至 /storage/boot_anim.bin
 */
static esp_err_t handle_boot_anim_upload(httpd_req_t *req)
{
    if (req->content_len <= 0 || req->content_len > 700 * 1024) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Invalid anim size");
    }

    FILE *fp = fopen(BOOT_ANIM_CUSTOM_PATH, "wb");
    if (fp == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Storage unavailable");
    }

    char *buf = malloc(2048);
    if (buf == NULL) {
        fclose(fp);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    }

    int remaining = req->content_len;
    while (remaining > 0) {
        int to_read = (remaining > 2048) ? 2048 : remaining;
        int n = httpd_req_recv(req, buf, to_read);
        if (n <= 0) {
            if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(buf);
            fclose(fp);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Upload failed");
        }
        fwrite(buf, 1, (size_t)n, fp);
        remaining -= n;
    }

    free(buf);
    fclose(fp);
    return httpd_resp_sendstr(req, "{\"ok\":true,\"path\":\"/storage/boot_anim.bin\"}");
}

/**
 * @brief 接收手機 App 傳送的 80x80 大端序 RGB565 食譜圖片並存至 SPIFFS
 */
static esp_err_t handle_recipe_img_upload(httpd_req_t *req)
{
    if (req->content_len != RECIPE_IMG_BYTES) {
        return httpd_resp_send_err(req, HTTPD_400_BAD_REQUEST, "Expect 12800 bytes (80x80 RGB565)");
    }

    FILE *fp = fopen(RECIPE_IMG_PATH, "wb");
    if (fp == NULL) {
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Storage unavailable");
    }

    char *buf = malloc(2048);
    if (buf == NULL) {
        fclose(fp);
        return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "OOM");
    }

    int remaining = req->content_len;
    while (remaining > 0) {
        int to_read = (remaining > 2048) ? 2048 : remaining;
        int n = httpd_req_recv(req, buf, to_read);
        if (n <= 0) {
            if (n == HTTPD_SOCK_ERR_TIMEOUT) continue;
            free(buf);
            fclose(fp);
            return httpd_resp_send_err(req, HTTPD_500_INTERNAL_SERVER_ERROR, "Upload failed");
        }
        fwrite(buf, 1, (size_t)n, fp);
        remaining -= n;
    }

    free(buf);
    fclose(fp);

    oven_cmd_t c = { .type = CMD_RECIPE_IMG_UPDATED };
    app_state_send_cmd(&c);
    ESP_LOGI(TAG, "已接收並更新 80x80 食譜圖片至 SPIFFS");
    httpd_resp_set_type(req, "application/json");
    return httpd_resp_sendstr(req, "{\"ok\":true}");
}

/* ==================== WebSocket 即時推播 ==================== */
static void register_ws_client(int fd)
{
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (s_ws_fds[i] == fd) return;
    }
    for (int i = 0; i < MAX_WS_CLIENTS; i++) {
        if (s_ws_fds[i] < 0) {
            s_ws_fds[i] = fd;
            return;
        }
    }
    s_ws_fds[0] = fd;
}

static esp_err_t handle_ws(httpd_req_t *req)
{
    if (req->method == HTTP_GET) {
        int fd = httpd_req_to_sockfd(req);
        register_ws_client(fd);
        ESP_LOGI(TAG, "WebSocket 客戶端連線 (fd=%d)", fd);
        return ESP_OK;
    }

    httpd_ws_frame_t frame = {0};
    esp_err_t ret = httpd_ws_recv_frame(req, &frame, 0);
    if (ret != ESP_OK) {
        return ret;
    }
    if (frame.len > 0 && frame.len < 512) {
        uint8_t *buf = calloc(1, frame.len + 1);
        if (buf != NULL) {
            frame.payload = buf;
            if (httpd_ws_recv_frame(req, &frame, frame.len) == ESP_OK && frame.type == HTTPD_WS_TYPE_PING) {
                frame.type = HTTPD_WS_TYPE_PONG;
                httpd_ws_send_frame(req, &frame);
            }
            free(buf);
        }
    }
    return ESP_OK;
}

static void ws_broadcast_task(void *arg)
{
    (void)arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1000));
        if (s_httpd == NULL) continue;

        bool has_any = false;
        for (int i = 0; i < MAX_WS_CLIENTS; i++) {
            if (s_ws_fds[i] >= 0) { has_any = true; break; }
        }
        if (!has_any) continue;

        char *json = build_status_json();
        if (json == NULL) continue;

        httpd_ws_frame_t pkt = {
            .type = HTTPD_WS_TYPE_TEXT,
            .payload = (uint8_t *)json,
            .len = strlen(json),
        };
        for (int i = 0; i < MAX_WS_CLIENTS; i++) {
            int fd = s_ws_fds[i];
            if (fd >= 0) {
                if (httpd_ws_send_frame_async(s_httpd, fd, &pkt) != ESP_OK) {
                    s_ws_fds[i] = -1;
                }
            }
        }
        free(json);
    }
}

/* ==================== UDP 區網自動探索（Port 4210） ==================== */
static void udp_discovery_task(void *arg)
{
    (void)arg;
    int sock = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (sock < 0) {
        vTaskDelete(NULL);
        return;
    }

    struct sockaddr_in addr = {
        .sin_family = AF_INET,
        .sin_port = htons(UDP_DISCOVER_PORT),
        .sin_addr.s_addr = htonl(INADDR_ANY),
    };
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        close(sock);
        vTaskDelete(NULL);
        return;
    }

    char rx[64];
    while (1) {
        struct sockaddr_in src = {0};
        socklen_t slen = sizeof(src);
        int len = recvfrom(sock, rx, sizeof(rx) - 1, 0, (struct sockaddr *)&src, &slen);
        if (len > 0) {
            rx[len] = '\0';
            if (strstr(rx, "OVEN_DISCOVER") != NULL) {
                char resp[128];
                snprintf(resp, sizeof(resp), "{\"device\":\"oven-pid\",\"net\":\"%s\",\"port\":80}", s_ip_str);
                sendto(sock, resp, strlen(resp), 0, (struct sockaddr *)&src, slen);
            }
        }
    }
}

/* ==================== Wi-Fi 事件與 SNTP 台灣校時 ==================== */
static void start_sntp_taiwan(void)
{
    setenv("TZ", "CST-8", 1);
    tzset();
    esp_sntp_config_t cfg = ESP_NETIF_SNTP_DEFAULT_CONFIG("pool.ntp.org");
    esp_netif_sntp_init(&cfg);
    ESP_LOGI(TAG, "已啟動 SNTP 台灣時區 (CST-8) 自動校時");
}

static void start_fallback_softap(void)
{
    if (s_ap_active) return;
    wifi_config_t ap_cfg = {
        .ap = {
            .ssid = SOFTAP_SSID,
            .ssid_len = (uint8_t)strlen(SOFTAP_SSID),
            .channel = 1,
            .max_connection = 4,
            .authmode = WIFI_AUTH_OPEN,
        },
    };
    esp_wifi_set_mode(WIFI_MODE_APSTA);
    esp_wifi_set_config(WIFI_IF_AP, &ap_cfg);
    s_ap_active = true;
    if (!s_sta_connected) {
        snprintf(s_ip_str, sizeof(s_ip_str), "AP:192.168.4.1");
    }
    ESP_LOGI(TAG, "已開啟備援配網熱點: %s (192.168.4.1)", SOFTAP_SSID);
}

static void wifi_event_handler(void *arg, esp_event_base_t base, int32_t id, void *data)
{
    (void)arg;
    if (base == WIFI_EVENT && id == WIFI_EVENT_STA_START) {
        esp_wifi_connect();
    } else if (base == WIFI_EVENT && id == WIFI_EVENT_STA_DISCONNECTED) {
        s_sta_connected = false;
        if (s_retry_cnt < 5) {
            s_retry_cnt++;
            esp_wifi_connect();
        } else {
            start_fallback_softap();
        }
    } else if (base == IP_EVENT && id == IP_EVENT_STA_GOT_IP) {
        ip_event_got_ip_t *ev = (ip_event_got_ip_t *)data;
        s_sta_connected = true;
        s_retry_cnt = 0;
        snprintf(s_ip_str, sizeof(s_ip_str), "IP:" IPSTR, IP2STR(&ev->ip_info.ip));
        ESP_LOGI(TAG, "Wi-Fi 連線成功！%s", s_ip_str);
        start_sntp_taiwan();
        mqtt_cloud_start();
    }
}

static esp_err_t start_http_server(void)
{
    httpd_config_t cfg = HTTPD_DEFAULT_CONFIG();
    cfg.max_uri_handlers = 12;
    cfg.stack_size = 6144;
    cfg.core_id = 0;

    esp_err_t ret = httpd_start(&s_httpd, &cfg);
    if (ret != ESP_OK) {
        return ret;
    }

    const httpd_uri_t uris[] = {
        { .uri = "/",              .method = HTTP_GET,  .handler = handle_index },
        { .uri = "/api/status",    .method = HTTP_GET,  .handler = handle_status },
        { .uri = "/api/history",   .method = HTTP_GET,  .handler = handle_history },
        { .uri = "/api/control",   .method = HTTP_POST, .handler = handle_control },
        { .uri = "/api/schedule",  .method = HTTP_POST, .handler = handle_schedule },
        { .uri = "/api/wifi",      .method = HTTP_POST, .handler = handle_wifi_save },
        { .uri = "/api/mqtt",      .method = HTTP_POST, .handler = handle_mqtt_save },
        { .uri = "/api/ota",        .method = HTTP_POST, .handler = handle_ota_upload },
        { .uri = "/api/boot-anim",  .method = HTTP_POST, .handler = handle_boot_anim_upload },
        { .uri = "/api/recipe-img", .method = HTTP_POST, .handler = handle_recipe_img_upload },
        { .uri = "/ws",             .method = HTTP_GET,  .handler = handle_ws, .is_websocket = true },
    };
    for (size_t i = 0; i < sizeof(uris) / sizeof(uris[0]); i++) {
        httpd_register_uri_handler(s_httpd, &uris[i]);
    }
    return ESP_OK;
}

esp_err_t net_server_start(void)
{
    ESP_ERROR_CHECK(esp_netif_init());
    ESP_ERROR_CHECK(esp_event_loop_create_default());
    esp_netif_create_default_wifi_sta();
    esp_netif_create_default_wifi_ap();

    wifi_init_config_t cfg = WIFI_INIT_CONFIG_DEFAULT();
    ESP_ERROR_CHECK(esp_wifi_init(&cfg));
    ESP_ERROR_CHECK(esp_event_handler_register(WIFI_EVENT, ESP_EVENT_ANY_ID, &wifi_event_handler, NULL));
    ESP_ERROR_CHECK(esp_event_handler_register(IP_EVENT, IP_EVENT_STA_GOT_IP, &wifi_event_handler, NULL));

    /* 從 NVS 讀取已儲存的 Wi-Fi 帳密（絕不硬編碼密碼） */
    char ssid[33] = {0};
    char pass[65] = {0};
    bool has_saved = false;

    nvs_handle_t nvs;
    if (nvs_open(WIFI_NVS_NS, NVS_READONLY, &nvs) == ESP_OK) {
        size_t slen = sizeof(ssid), plen = sizeof(pass);
        if (nvs_get_str(nvs, WIFI_NVS_SSID, ssid, &slen) == ESP_OK && strlen(ssid) > 0) {
            nvs_get_str(nvs, WIFI_NVS_PASS, pass, &plen);
            has_saved = true;
        }
        nvs_close(nvs);
    }

    if (has_saved) {
        wifi_config_t sta_cfg = {0};
        strncpy((char *)sta_cfg.sta.ssid, ssid, sizeof(sta_cfg.sta.ssid) - 1);
        strncpy((char *)sta_cfg.sta.password, pass, sizeof(sta_cfg.sta.password) - 1);
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
        ESP_ERROR_CHECK(esp_wifi_set_config(WIFI_IF_STA, &sta_cfg));
        snprintf(s_ip_str, sizeof(s_ip_str), "連線中...");
    } else {
        ESP_ERROR_CHECK(esp_wifi_set_mode(WIFI_MODE_APSTA));
        start_fallback_softap();
    }

    ESP_ERROR_CHECK(esp_wifi_start());
    ESP_ERROR_CHECK(start_http_server());

    xTaskCreatePinnedToCore(ws_broadcast_task, "ws_push", 3072, NULL, 2, NULL, 0);
    xTaskCreatePinnedToCore(udp_discovery_task, "udp_disc", 3072, NULL, 1, NULL, 0);

    ESP_LOGI(TAG, "網路服務已啟動（Port 80 REST/WS/OTA + Port 4210 UDP 探索）");
    return ESP_OK;
}

esp_err_t net_server_scan_wifi(wifi_ap_record_t *out_list, uint16_t max_count, uint16_t *out_count)
{
    if (out_list == NULL || out_count == NULL || max_count == 0) {
        return ESP_ERR_INVALID_ARG;
    }
    *out_count = 0;

    /* 確保處於含 STA 的模式才能掃描 */
    esp_wifi_disconnect();
    wifi_scan_config_t scan_cfg = { .show_hidden = false };
    esp_err_t ret = esp_wifi_scan_start(&scan_cfg, true);
    if (ret != ESP_OK) {
        ESP_LOGW(TAG, "Wi-Fi 掃描失敗: %s", esp_err_to_name(ret));
        return ret;
    }

    uint16_t num = max_count;
    ret = esp_wifi_scan_get_ap_records(&num, out_list);
    if (ret == ESP_OK) {
        *out_count = num;
    }
    return ret;
}

esp_err_t net_server_save_and_connect(const char *ssid, const char *password)
{
    if (ssid == NULL || strlen(ssid) == 0) {
        return ESP_ERR_INVALID_ARG;
    }

    nvs_handle_t nvs;
    esp_err_t ret = nvs_open(WIFI_NVS_NS, NVS_READWRITE, &nvs);
    if (ret != ESP_OK) {
        return ret;
    }
    nvs_set_str(nvs, WIFI_NVS_SSID, ssid);
    nvs_set_str(nvs, WIFI_NVS_PASS, password ? password : "");
    ret = nvs_commit(nvs);
    nvs_close(nvs);
    if (ret != ESP_OK) {
        return ret;
    }

    wifi_config_t sta_cfg = {0};
    strncpy((char *)sta_cfg.sta.ssid, ssid, sizeof(sta_cfg.sta.ssid) - 1);
    if (password != NULL) {
        strncpy((char *)sta_cfg.sta.password, password, sizeof(sta_cfg.sta.password) - 1);
    }

    s_retry_cnt = 0;
    s_sta_connected = false;
    snprintf(s_ip_str, sizeof(s_ip_str), "連線中...");

    esp_wifi_disconnect();
    esp_wifi_set_config(WIFI_IF_STA, &sta_cfg);
    return esp_wifi_connect();
}

void net_server_get_status_str(char *out_buf, size_t buf_len)
{
    if (out_buf == NULL || buf_len == 0) return;
    snprintf(out_buf, buf_len, "%s", s_ip_str);
}

bool net_server_is_time_synced(void)
{
    time_t now = 0;
    time(&now);
    return (now > 1700000000L);
}
