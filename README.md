# 雙加熱管獨立 PID 烤箱溫控系統（ESP32-2432S028 + Kotlin Android App）

將家用烤箱改裝為「**上火、下火獨立雙 PID 溫控系統**」，兼顧 **低溫優格發酵（40°C～45°C、嚴防過衝）** 與 **一般烘焙（60°C～250°C）**，搭配 2.8 吋觸控螢幕、30A 總控安全繼電器、照明燈與循環風扇控制，以及未來 Kotlin Android App 區域網路即時監控與預約定時。

---

## 專案架構（Monorepo）

```text
oven-pid-controller/
├── README.md                # 本文件（規格書、接線表與即時開發進度）
├── firmware/                # ESP-IDF v5.5 韌體（ESP32-2432S028 雙 USB 版）
│   ├── CMakeLists.txt
│   ├── sdkconfig.defaults
│   └── main/
│       ├── CMakeLists.txt
│       ├── Kconfig.projbuild
│       ├── board_pins.h     # GPIO 與 PCF8574T 位元定義
│       └── app_main.c       # 系統進入點（目前為階段 1 螢幕/觸控點亮測試）
├── android-app/             # 預留：Kotlin Android App（階段 3 開發）
└── docs/                    # 預留：接線圖、REST/WebSocket API 文件
```

---

## 硬體規格與腳位分配（定案：方案 A 免焊改板）

### 主控與顯示
- **開發板**：ESP32-2432S028（雙 USB 改版：Micro-USB + Type-C，ESP-WROOM-32）
- **螢幕**：2.8 吋 240×320 TFT（HSPI：`MOSI=13`, `MISO=12`, `SCLK=14`, `CS=15`, `DC=2`, `BL=21`）
- **觸控**：XPT2046 電阻觸控（軟體 SPI：`CLK=25`, `MOSI=32`, `MISO=39`, `CS=33`, `IRQ=36`）
- **預留語音**：板載 `Speak` 2P 接口（`GPIO 26`，未來擴充語音提示用）

### 外部控制與感測腳位表
| 來源接口 | ESP32 腳位 | 連接目標 | 備註與安全設計 |
| :--- | :--- | :--- | :--- |
| **TF 卡槽排線** | `GPIO 18` | 雙 MAX31855 `CLK` | VSPI CLK（降頻 1～2 MHz 抗干擾） |
| **TF 卡槽排線** | `GPIO 19` | 雙 MAX31855 `DO (MISO)` | VSPI MISO（MAX31855 無需 MOSI） |
| **TF 卡槽排線** | `GPIO 5` | 上火 MAX31855 `CS_TOP` | Active-LOW；開機預設 HIGH = 安全未選取 |
| **TF 卡槽排線** | `GPIO 23` | 下火 MAX31855 `CS_BOT` | Active-LOW；感測端並聯 `0.1µF (104)` 電容 |
| **4P 1.25mm 擴充座** | `GPIO 22` | 準位轉換 `LV` → PCF8574T `SCL` | I2C 100kHz + 軟體 Bus Recovery |
| **4P 1.25mm 擴充座** | `GPIO 27` | 準位轉換 `LV` → PCF8574T `SDA` | 同上 |
| **PCF8574T (5V)** | `P0` / `P1` | 上火 SSR `-` / 下火 SSR `-` | SSR `+` 接 5V；上電 HIGH=關、LOW=導通 |
| **PCF8574T (5V)** | `P2` | **30A 總控繼電器**（LOW 觸發） | 串聯 AC 加熱總迴路，防待機帶電與 SSR 擊穿 |
| **PCF8574T (5V)** | `P3` / `P4` | **2 路 10A 紅板**（燈 / 風扇） | 跳線設 LOW 觸發；燈泡可作為優格微幅保溫選項 |
| **PCF8574T (5V)** | `P5`～`P7` | 預留 | 蜂鳴器、烤箱門微動開關等 |

### 硬體安全紅線
1. **AC 總火線必須保留原烤箱機械式溫度保險絲／超溫斷路開關**。
2. **總控繼電器必須使用 20A～30A 規格**（不可用 10A 小繼電器切總加熱迴路）。
3. **K 型熱電偶探頭不可接觸烤箱接地金屬外殼**（避免 MAX31855 報 `SCG` 短路錯誤）。
4. **SSR 須加裝散熱片與散熱膏**，並遠離高溫腔體。

---

## 軟體架構特色（ESP-IDF + FreeRTOS）

- **雙核心隔離**：
  - **Core 1（高優先權）**：MAX31855 讀取、雙迴路獨立 PID + TPO、故障鎖定保護、智慧雙軌預約定時、TWDT 看門狗。
  - **Core 0（一般優先權）**：TFT 觸控 UI、Wi-Fi、SNTP 台灣時區校時（`CST-8`）、HTTP REST API + WebSocket（Port 80）+ mDNS（`oven.local`）。
- **低溫優格防過衝**：10～20 秒長 TPO 週期、輸出上限限幅（5%～15%）、積分分離、量測值微分煞車、超溫硬切天花板、可選「傳統燈泡輔助保溫」與循環風扇均溫。
- **智慧雙軌預約定時**：無 Wi-Fi 時使用倒數計時；連上 Wi-Fi 自動 NTP 對時，支援指定時間啟動與關機。
- **手機 Wi-Fi OTA 無線更新（4MB 雙分區防變磚）**：規劃 `ota_0 (1.5MB)` + `ota_1 (1.5MB)` + `storage (~960KB)`，裝機後無須拆殼接 USB，直接由手機 App 或瀏覽器上傳 `.bin` 更新韌體，支援啟動異常自動回滾（Rollback）。
- **科技感開機動畫＋預留自訂上傳**：內建約 3～4 秒科技感開機動畫（掃描光束、雙加熱管充能條、系統自檢），並預留 `storage` 分區與上傳 API（`POST /api/boot-anim`），未來可由手機上傳自訂動畫序列。
- **板載喇叭音效系統（`GPIO 26` DAC）**：開機啟動音效、觸控點擊回饋、模式切換、烘焙/發酵完成旋律、安全超溫警報音（支援靜音與音量調整；未來插上 8Ω 小喇叭立即生效）。
- **螢幕保護程式（Screensaver）**：長時間無操作自動以 LEDC PWM 漸暗背光，切換為防烙印極簡浮動大字時鐘／上下火溫度顯示，輕觸任一處先喚醒不誤觸按鈕，兼顧遠端維護與夜間發酵體驗。
- **虛擬烤箱模擬模式（`CONFIG_OVEN_SIMULATION_MODE`）**：硬體尚未到齊前，可直接在 ESP32 實機上跑熱力學模擬、測試螢幕與 Android App 連線；零件到貨後一鍵切回真實硬體模式。

---

## 開發進度追蹤（Roadmap）

- [x] **階段 0：系統架構定案與硬體腳位規劃**（ESP-IDF、方案 A PCF8574T、優格防過衝、雙軌預約定時）
- [x] **階段 1：ESP32-2432S028 螢幕與觸控點亮驗證**（已實機確認 ST7789、BGR 色彩正確、橫向 320×240、4MB Flash、XPT2046 觸控正常）
- [x] **階段 2：ESP32 完整韌體（含虛擬烤箱模擬模式）**
  - [x] **階段 2A**：4MB 雙 OTA 客製分區表（`ota_0` / `ota_1` / `storage` + 回滾保護）、3.5 秒科技感開機動畫（預留 SPIFFS 自訂動畫）、`GPIO 26` 硬體 DAC 音效引擎、3 點 NVS 觸控自動校正精靈、防烙印 PWM 漸暗螢幕保護程式
  - [x] **階段 2B**：雙核心溫控架構（Core 1 高優先權 + TWDT）、雙迴路獨立 PID（含優格防過衝＋燈泡輔助）、虛擬烤箱熱力學模擬、安全保護鎖定與雙軌預約定時
  - [x] **階段 2C**：全繁體中文 2.8 吋觸控 UI（16×16 繁中字庫、主控頁、輔助預約頁、系統設定頁、全紅故障警報頁）
  - [x] **階段 2D**：ESP32 觸控 Wi-Fi 掃描＋英文/數字/符號小鍵盤配網（NVS 儲存＋`OvenPID-Setup` 備援熱點）、SNTP 台灣校時、UDP 區網探索、Port 80 HTTP REST API + WebSocket 推播 + 手機 Wi-Fi OTA 無線更新（詳見 `docs/API_SPEC.md`）
- [x] **階段 3：Kotlin Android App 開發與編譯完成**（Jetpack Compose Material 3 科技暗色介面、UDP 區網自動探索、WebSocket 即時雙曲線、遠端調溫與燈/風扇控制、智慧雙軌預約定時、手機一鍵推播 OTA `.bin` 更新與自訂開機動畫上傳）
  - [x] **階段 3B（跨網路升級）**：ESP32 ＋ Android App 雙軌連線（在家區網直連、出門 4G/5G 自動切換 **雲端 MQTT TLS 8883 加密**；支援 App 一鍵同步 MQTT 帳密至 ESP32 NVS、跨網啟動高溫烘焙二次安全確認、網路感知一鍵智慧連線）
  - [x] **階段 3C（智慧食譜＋跨裝置圖傳）**：App 內建 10 道精選食譜與卡通美食插畫（優格、烤全雞、鹽烤鮮魚、戚風蛋糕、厚切牛排、台式甜麵包、歐式鄉村麵包、低溫烤堅果、黃金烤地瓜、香脆披薩），點擊即可一鍵設定溫度/時間/風扇，並自動將圖片壓縮為 `80×80` RGB565（12.8 KB）透過 `POST /api/recipe-img` 傳至 ESP32 螢幕與螢幕保護顯示
- [ ] **階段 4：外接硬體到貨實裝與安全驗收**（切換真實硬體模式、MAX31855/PCF8574T/SSR/30A 繼電器實測、接上喇叭）

---

## 建置與燒錄方式

### 1. ESP32 韌體（ESP-IDF v5.5）

```powershell
# 1. 載入 ESP-IDF 環境
C:\Espressif\frameworks\esp-idf-v5.5.5\export.ps1

# 2. 進入韌體目錄並編譯
cd firmware
idf.py set-target esp32
idf.py build

# 3. 燒錄並開啟序列埠監視器（請替換為實際 COM 埠）
idf.py -p COM4 flash monitor
```

### 2. Kotlin Android App（JDK 17 + Gradle 8.7）

```powershell
$env:JAVA_HOME = "C:\Users\WU\.jdks\ms-17.0.20.1"
cd android-app
.\gradlew.bat assembleDebug
# 產出 APK：android-app\app\build\outputs\apk\debug\app-debug.apk
```
