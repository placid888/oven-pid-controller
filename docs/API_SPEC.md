# 烤箱溫控系統區域網路 API 規格書（供 Kotlin Android App 串接）

本文件定義 ESP32-2432S028（Port 80）與未來 Kotlin Android App 之間的通訊協定。

---

## 1. 區域網路自動探索（UDP Broadcast）

- **Port**：`4210`（UDP）
- **App 發送廣播封包**：`OVEN_DISCOVER`
- **ESP32 回覆 JSON**：
  ```json
  {"device":"oven-pid","net":"IP:192.168.1.50","port":80}
  ```

---

## 2. WebSocket 即時狀態推播

- **URL**：`ws://<ESP32_IP>/ws`
- **推播頻率**：ESP32 每 `1 秒` 主動推送一筆最新系統狀態 JSON（格式與 `GET /api/status` 相同），供 App 即時繪製上下火雙曲線與狀態燈號。

---

## 3. HTTP REST API

### 3.1 取得即時狀態
- **Endpoint**：`GET /api/status`
- **回應範例**：
  ```json
  {
    "mode": "yogurt",
    "mode_zh": "優格發酵",
    "fault": 0,
    "fault_zh": "正常",
    "sim_mode": true,
    "top_temp": 41.8,
    "bot_temp": 42.0,
    "top_target": 42,
    "bot_target": 42,
    "top_output_pct": 0,
    "bot_output_pct": 8,
    "top_ssr": false,
    "bot_ssr": false,
    "relay_main": true,
    "relay_light": true,
    "relay_fan": true,
    "yogurt_bulb_assist": true,
    "sched_state": 2,
    "sched_delay_sec": 0,
    "sched_run_sec": 28400,
    "net": "IP:192.168.1.50",
    "time_synced": true,
    "fw_version": "830b3f2"
  }
  ```

### 3.2 取得最近 5 分鐘歷史溫度曲線（每 5 秒一筆，最多 60 筆）
- **Endpoint**：`GET /api/history`
- **回應範例**：
  ```json
  {"top":[26.0,27.2,29.5],"bot":[26.0,28.1,31.0]}
  ```

### 3.3 控制指令（可單獨或合併傳送欄位）
- **Endpoint**：`POST /api/control`
- **Body 範例**：
  ```json
  {
    "mode": "yogurt",
    "top_target": 42.0,
    "bot_target": 42.0,
    "toggle_light": false,
    "toggle_fan": false,
    "toggle_bulb_assist": false,
    "clear_fault": false
  }
  ```
  - `mode` 可選：`"standby"`、`"yogurt"`、`"bake"`。

### 3.4 智慧雙軌預約定時
- **Endpoint**：`POST /api/schedule`
- **倒數制範例**（無網路亦可用）：
  ```json
  {"mode":"yogurt","delay_sec":3600,"run_sec":28800}
  ```
- **指定時間範例**（已 SNTP 校時自動換算延遲秒數）：
  ```json
  {"mode":"yogurt","start_hour":7,"start_min":0,"run_sec":28800}
  ```
- **取消預約**：
  ```json
  {"cancel":true}
  ```

### 3.5 Wi-Fi 設定（儲存至 NVS 並立即連線）
- **Endpoint**：`POST /api/wifi`
- **Body**：`{"ssid":"HomeWiFi","pass":"your_password"}`

### 3.6 手機 Wi-Fi OTA 無線韌體更新
- **Endpoint**：`POST /api/ota`
- **Body**：原始編譯產出的 `oven_pid_controller.bin` 二進位資料流（`application/octet-stream`）。
- **安全機制**：上傳開始前自動切換待機切斷加熱、寫入閒置分區（`ota_0` / `ota_1`）、校驗通過後自動重啟；若新版啟動失敗將由 Bootloader 自動回滾至舊版。

### 3.7 預留：上傳自訂開機動畫
- **Endpoint**：`POST /api/boot-anim`
- **Body**：自訂動畫檔（上限 700 KB），儲存至 SPIFFS `/storage/boot_anim.bin`。

### 3.8 雲端 MQTT TLS 跨網設定（儲存至 NVS，絕不硬編碼）
- **Endpoint**：`POST /api/mqtt`
- **Body**：
  ```json
  {"host":"xxx.s1.eu.hivemq.cloud","port":8883,"user":"myuser","pass":"mypass","dev_id":"oven01"}
  ```

---

## 4. 雲端跨網 MQTT（TLS 8883）Topic 規範

- **狀態推播（ESP32 → 手機 App，每 1.5 秒）**：`oven/<dev_id>/status`（JSON 格式與 `GET /api/status` 相同）
- **遠端控制（手機 App → ESP32，QoS 1）**：`oven/<dev_id>/cmd`（JSON 格式與 `POST /api/control` 相同；若需預約可帶入 `"schedule": { ... }` 物件）
