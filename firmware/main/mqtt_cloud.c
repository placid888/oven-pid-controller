/**
 * @file mqtt_cloud.c
 * @brief ESP-IDF esp_mqtt_client + TLS 根憑證套件實作（支援 HiveMQ Cloud / EMQX Cloud）
 */

#include "mqtt_cloud.h"
#include "app_state.h"

#include <stdio.h>
#include <string.h>
#include "freertos/FreeRTOS.h"
#include "freertos/task.h"
#include "esp_log.h"
#include "esp_crt_bundle.h"
#include "esp_app_desc.h"
#include "mqtt_client.h"
#include "nvs.h"
#include "cJSON.h"

static const char *TAG = "MQTT_CLOUD";

#define MQTT_NVS_NS     "mqtt_cfg"

static esp_mqtt_client_handle_t s_client = NULL;
static bool s_connected = false;
static bool s_pub_task_started = false;

static char s_host[96] = {0};
static uint16_t s_port = 8883;
static char s_user[64] = {0};
static char s_pass[64] = {0};
static char s_dev_id[32] = "oven01";
static char s_topic_status[64] = {0};
static char s_topic_cmd[64] = {0};
static char s_topic_img[64] = {0};
static FILE *s_img_fp = NULL;
static bool s_receiving_img = false;

#define RECIPE_IMG_PATH     "/storage/recipe_img.bin"
#define RECIPE_IMG_BYTES    (80 * 80 * 2)

static void load_mqtt_nvs(void)
{
    nvs_handle_t nvs;
    if (nvs_open(MQTT_NVS_NS, NVS_READONLY, &nvs) != ESP_OK) {
        return;
    }
    size_t len;
    len = sizeof(s_host);   nvs_get_str(nvs, "host", s_host, &len);
    len = sizeof(s_user);   nvs_get_str(nvs, "user", s_user, &len);
    len = sizeof(s_pass);   nvs_get_str(nvs, "pass", s_pass, &len);
    len = sizeof(s_dev_id); if (nvs_get_str(nvs, "dev_id", s_dev_id, &len) != ESP_OK || strlen(s_dev_id) == 0) {
        strncpy(s_dev_id, "oven01", sizeof(s_dev_id) - 1);
    }
    uint16_t p = 8883;
    if (nvs_get_u16(nvs, "port", &p) == ESP_OK && p > 0) {
        s_port = p;
    }
    nvs_close(nvs);
}

static void handle_cloud_cmd_json(const char *data, int data_len)
{
    if (data == NULL || data_len <= 0 || data_len > 1024) {
        return;
    }
    char *buf = malloc((size_t)data_len + 1);
    if (buf == NULL) return;
    memcpy(buf, data, (size_t)data_len);
    buf[data_len] = '\0';

    cJSON *root = cJSON_Parse(buf);
    free(buf);
    if (root == NULL) {
        ESP_LOGW(TAG, "收到無效 MQTT JSON 指令");
        return;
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

    /* 支援雲端一鍵套用食譜 */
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

    /* 支援雲端預約設定與取消 */
    cJSON *j_sched = cJSON_GetObjectItem(root, "schedule");
    if (cJSON_IsObject(j_sched)) {
        if (cJSON_IsTrue(cJSON_GetObjectItem(j_sched, "cancel"))) {
            oven_cmd_t c = { .type = CMD_CANCEL_SCHEDULE };
            app_state_send_cmd(&c);
        } else {
            oven_cmd_t c = { .type = CMD_SET_SCHEDULE, .mode_val = OVEN_MODE_YOGURT };
            cJSON *sm = cJSON_GetObjectItem(j_sched, "mode");
            if (cJSON_IsString(sm) && strcmp(sm->valuestring, "bake") == 0) {
                c.mode_val = OVEN_MODE_BAKE;
            }
            cJSON *jd = cJSON_GetObjectItem(j_sched, "delay_sec");
            cJSON *jr = cJSON_GetObjectItem(j_sched, "run_sec");
            if (cJSON_IsNumber(jd) && jd->valuedouble >= 0) c.delay_sec = (uint32_t)jd->valuedouble;
            if (cJSON_IsNumber(jr) && jr->valuedouble >= 0) c.run_sec = (uint32_t)jr->valuedouble;
            app_state_send_cmd(&c);
        }
    }

    cJSON_Delete(root);
}

static void mqtt_event_handler(void *handler_args, esp_event_base_t base, int32_t event_id, void *event_data)
{
    (void)handler_args;
    (void)base;
    esp_mqtt_event_handle_t ev = (esp_mqtt_event_handle_t)event_data;

    switch ((esp_mqtt_event_id_t)event_id) {
        case MQTT_EVENT_CONNECTED:
            s_connected = true;
            ESP_LOGI(TAG, "雲端 MQTT TLS 連線成功！訂閱 %s 與 %s", s_topic_cmd, s_topic_img);
            esp_mqtt_client_subscribe(s_client, s_topic_cmd, 1);
            esp_mqtt_client_subscribe(s_client, s_topic_img, 0);
            break;
        case MQTT_EVENT_DISCONNECTED:
            s_connected = false;
            if (s_img_fp != NULL) { fclose(s_img_fp); s_img_fp = NULL; }
            s_receiving_img = false;
            ESP_LOGW(TAG, "雲端 MQTT 連線中斷，等待自動重連");
            break;
        case MQTT_EVENT_DATA:
            /* 首個分片帶 topic，後續分片 topic_len==0，需靠狀態旗標續寫 */
            if (ev->topic_len > 0) {
                s_receiving_img = (strncmp(ev->topic, s_topic_img, (size_t)ev->topic_len) == 0);
                if (!s_receiving_img && strncmp(ev->topic, s_topic_cmd, (size_t)ev->topic_len) == 0) {
                    handle_cloud_cmd_json(ev->data, ev->data_len);
                }
            }
            if (s_receiving_img && ev->total_data_len == RECIPE_IMG_BYTES) {
                if (ev->current_data_offset == 0) {
                    if (s_img_fp != NULL) { fclose(s_img_fp); s_img_fp = NULL; }
                    s_img_fp = fopen(RECIPE_IMG_PATH, "wb");
                }
                if (s_img_fp != NULL && ev->data_len > 0) {
                    fwrite(ev->data, 1, (size_t)ev->data_len, s_img_fp);
                }
                if (ev->current_data_offset + ev->data_len >= ev->total_data_len) {
                    if (s_img_fp != NULL) { fclose(s_img_fp); s_img_fp = NULL; }
                    s_receiving_img = false;
                    oven_cmd_t c = { .type = CMD_RECIPE_IMG_UPDATED };
                    app_state_send_cmd(&c);
                    ESP_LOGI(TAG, "已透過雲端 MQTT 接收完整 80x80 食譜圖片！");
                }
            }
            break;
        case MQTT_EVENT_ERROR:
            ESP_LOGE(TAG, "雲端 MQTT 發生連線錯誤");
            break;
        default:
            break;
    }
}

static void mqtt_publish_task(void *arg)
{
    (void)arg;
    while (1) {
        vTaskDelay(pdMS_TO_TICKS(1500));
        if (!s_connected || s_client == NULL) {
            continue;
        }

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

        const esp_app_desc_t *desc = esp_app_get_description();
        cJSON_AddStringToObject(root, "fw_version", desc ? desc->version : "unknown");

        char *json = cJSON_PrintUnformatted(root);
        cJSON_Delete(root);
        if (json != NULL) {
            esp_mqtt_client_publish(s_client, s_topic_status, json, 0, 0, 0);
            free(json);
        }
    }
}

static esp_err_t start_client_internal(void)
{
    if (s_client != NULL) {
        esp_mqtt_client_stop(s_client);
        esp_mqtt_client_destroy(s_client);
        s_client = NULL;
        s_connected = false;
    }

    if (strlen(s_host) == 0) {
        ESP_LOGI(TAG, "尚未設定雲端 MQTT 主機，維持純區網模式");
        return ESP_OK;
    }

    snprintf(s_topic_status, sizeof(s_topic_status), "oven/%s/status", s_dev_id);
    snprintf(s_topic_cmd, sizeof(s_topic_cmd), "oven/%s/cmd", s_dev_id);
    snprintf(s_topic_img, sizeof(s_topic_img), "oven/%s/img", s_dev_id);

    char uri[140];
    snprintf(uri, sizeof(uri), "mqtts://%s:%u", s_host, (unsigned)s_port);

    esp_mqtt_client_config_t cfg = {
        .broker.address.uri = uri,
        .broker.verification.crt_bundle_attach = esp_crt_bundle_attach,
        .credentials.username = (strlen(s_user) > 0) ? s_user : NULL,
        .credentials.authentication.password = (strlen(s_pass) > 0) ? s_pass : NULL,
        .network.reconnect_timeout_ms = 5000,
    };

    s_client = esp_mqtt_client_init(&cfg);
    if (s_client == NULL) {
        ESP_LOGE(TAG, "esp_mqtt_client_init 失敗");
        return ESP_FAIL;
    }

    esp_mqtt_client_register_event(s_client, ESP_EVENT_ANY_ID, mqtt_event_handler, NULL);
    esp_err_t ret = esp_mqtt_client_start(s_client);
    if (ret == ESP_OK && !s_pub_task_started) {
        s_pub_task_started = true;
        xTaskCreatePinnedToCore(mqtt_publish_task, "mqtt_pub", 3584, NULL, 2, NULL, 0);
    }
    return ret;
}

esp_err_t mqtt_cloud_start(void)
{
    load_mqtt_nvs();
    return start_client_internal();
}

esp_err_t mqtt_cloud_save_config(const char *host, uint16_t port,
                                 const char *user, const char *pass,
                                 const char *dev_id)
{
    if (host == NULL) {
        return ESP_ERR_INVALID_ARG;
    }

    strncpy(s_host, host, sizeof(s_host) - 1);
    s_host[sizeof(s_host) - 1] = '\0';
    s_port = (port == 0) ? 8883 : port;

    strncpy(s_user, user ? user : "", sizeof(s_user) - 1);
    s_user[sizeof(s_user) - 1] = '\0';
    strncpy(s_pass, pass ? pass : "", sizeof(s_pass) - 1);
    s_pass[sizeof(s_pass) - 1] = '\0';

    if (dev_id != NULL && strlen(dev_id) > 0) {
        strncpy(s_dev_id, dev_id, sizeof(s_dev_id) - 1);
        s_dev_id[sizeof(s_dev_id) - 1] = '\0';
    }

    nvs_handle_t nvs;
    esp_err_t ret = nvs_open(MQTT_NVS_NS, NVS_READWRITE, &nvs);
    if (ret != ESP_OK) {
        return ret;
    }
    nvs_set_str(nvs, "host", s_host);
    nvs_set_u16(nvs, "port", s_port);
    nvs_set_str(nvs, "user", s_user);
    nvs_set_str(nvs, "pass", s_pass);
    nvs_set_str(nvs, "dev_id", s_dev_id);
    ret = nvs_commit(nvs);
    nvs_close(nvs);
    if (ret != ESP_OK) {
        return ret;
    }

    ESP_LOGI(TAG, "已儲存雲端 MQTT 設定 (%s:%u, dev=%s)", s_host, (unsigned)s_port, s_dev_id);
    return start_client_internal();
}

bool mqtt_cloud_is_connected(void)
{
    return s_connected;
}

void mqtt_cloud_get_info(char *out_host, size_t host_len, char *out_dev_id, size_t id_len)
{
    if (out_host && host_len > 0) snprintf(out_host, host_len, "%s", s_host);
    if (out_dev_id && id_len > 0) snprintf(out_dev_id, id_len, "%s", s_dev_id);
}
