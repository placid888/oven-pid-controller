package com.ovenpid.app.ui

import android.app.Application
import android.content.Context
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.ovenpid.app.data.MqttCloudClient
import com.ovenpid.app.data.MqttConfig
import com.ovenpid.app.data.OvenRepository
import com.ovenpid.app.data.OvenStatus
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import org.json.JSONObject

enum class ConnChannel { LAN, CLOUD }

data class OvenUiState(
    val ip: String = "192.168.4.1",
    val channel: ConnChannel = ConnChannel.LAN,
    val isConnected: Boolean = false,
    val isScanning: Boolean = false,
    val connMessage: String = "尚未連線",
    val status: OvenStatus = OvenStatus(),
    val historyTop: List<Float> = emptyList(),
    val historyBot: List<Float> = emptyList(),
    val mqttConfig: MqttConfig = MqttConfig(),
    val mqttSyncMessage: String = "",
    val otaBusy: Boolean = false,
    val otaProgress: Int = 0,
    val otaMessage: String = ""
)

class OvenViewModel(application: Application) : AndroidViewModel(application) {

    private val repo = OvenRepository()
    private val mqttClient = MqttCloudClient()
    private val prefs = application.getSharedPreferences("oven_prefs", Context.MODE_PRIVATE)

    private val _uiState = MutableStateFlow(
        OvenUiState(
            ip = prefs.getString("last_ip", "192.168.4.1") ?: "192.168.4.1",
            mqttConfig = MqttConfig(
                host = prefs.getString("mqtt_host", "") ?: "",
                port = prefs.getInt("mqtt_port", 8883),
                user = prefs.getString("mqtt_user", "") ?: "",
                pass = prefs.getString("mqtt_pass", "") ?: "",
                devId = prefs.getString("mqtt_dev_id", "oven01") ?: "oven01"
            )
        )
    )
    val uiState: StateFlow<OvenUiState> = _uiState.asStateFlow()

    init {
        discoverAndConnect()
    }

    fun updateIpInput(newIp: String) {
        _uiState.update { it.copy(ip = newIp.trim()) }
    }

    /**
     * 智慧雙軌自動連線：優先搜尋家用區網直連；若在外面（4G/5G）找不到且已設定 MQTT，自動切換雲端 TLS
     */
    fun discoverAndConnect() {
        viewModelScope.launch {
            _uiState.update { it.copy(isScanning = true, connMessage = "正在區網自動搜尋烤箱...") }
            val res = repo.discoverOvenIp()
            res.onSuccess { foundIp ->
                saveIp(foundIp)
                _uiState.update {
                    it.copy(ip = foundIp, isScanning = false, channel = ConnChannel.LAN, connMessage = "找到區網烤箱 $foundIp")
                }
                connectLanInternal(foundIp)
            }.onFailure {
                _uiState.update { it.copy(isScanning = false) }
                // 若有設定雲端 MQTT，嘗試直接測試舊 IP，失敗就自動切雲端
                val fallbackIp = _uiState.value.ip.trim()
                val lanTry = if (fallbackIp.isNotBlank()) repo.fetchStatus(fallbackIp) else Result.failure(Exception("No IP"))
                if (lanTry.isSuccess) {
                    connectLanInternal(fallbackIp)
                } else if (_uiState.value.mqttConfig.host.isNotBlank()) {
                    connectCloud()
                } else {
                    _uiState.update { it.copy(isConnected = false, connMessage = "未找到區網烤箱（可在「裝置OTA」設定雲端跨網）") }
                }
            }
        }
    }

    fun connectToCurrentIp() {
        val ip = _uiState.value.ip.trim()
        if (ip.isBlank()) return
        saveIp(ip)
        viewModelScope.launch { connectLanInternal(ip) }
    }

    private suspend fun connectLanInternal(ip: String) {
        mqttClient.disconnect()
        _uiState.update { it.copy(channel = ConnChannel.LAN, connMessage = "正在連線區網 $ip ...") }

        repo.fetchStatus(ip).onSuccess { st ->
            _uiState.update { it.copy(status = st, isConnected = true, connMessage = "[區網] 已連線 ($ip)") }
        }
        repo.fetchHistory(ip).onSuccess { hist ->
            _uiState.update { it.copy(historyTop = hist.top, historyBot = hist.bot) }
        }

        repo.connectWebSocket(
            ip = ip,
            onConnected = {
                _uiState.update { it.copy(channel = ConnChannel.LAN, isConnected = true, connMessage = "[區網] 即時連線中 ($ip)") }
            },
            onStatus = { st -> pushIncomingStatus(st) },
            onDisconnected = { reason ->
                if (_uiState.value.channel == ConnChannel.LAN) {
                    _uiState.update { it.copy(isConnected = false, connMessage = "[區網] 連線中斷: $reason") }
                }
            }
        )
    }

    fun connectCloud() {
        val cfg = _uiState.value.mqttConfig
        if (cfg.host.isBlank()) {
            _uiState.update { it.copy(connMessage = "請先在「裝置OTA」填寫雲端 MQTT 伺服器") }
            return
        }
        repo.disconnectWebSocket()
        viewModelScope.launch {
            _uiState.update { it.copy(channel = ConnChannel.CLOUD, isConnected = false, connMessage = "[雲端TLS] 連線至 ${cfg.host} ...") }
            mqttClient.connect(
                cfg = cfg,
                onConnected = {
                    _uiState.update { it.copy(channel = ConnChannel.CLOUD, isConnected = true, connMessage = "[雲端TLS] 跨網即時連線中") }
                },
                onStatus = { st -> pushIncomingStatus(st) },
                onDisconnected = { reason ->
                    if (_uiState.value.channel == ConnChannel.CLOUD) {
                        _uiState.update { it.copy(isConnected = false, connMessage = "[雲端TLS] $reason") }
                    }
                }
            )
        }
    }

    private fun pushIncomingStatus(st: OvenStatus) {
        _uiState.update { cur ->
            val nextTop = (cur.historyTop + st.topTemp).takeLast(60)
            val nextBot = (cur.historyBot + st.botTemp).takeLast(60)
            cur.copy(
                isConnected = true,
                status = st,
                historyTop = nextTop,
                historyBot = nextBot
            )
        }
    }

    private fun saveIp(ip: String) {
        prefs.edit().putString("last_ip", ip).apply()
    }

    fun saveAndSyncMqttConfig(cfg: MqttConfig, syncToEsp32: Boolean) {
        prefs.edit()
            .putString("mqtt_host", cfg.host.trim())
            .putInt("mqtt_port", cfg.port)
            .putString("mqtt_user", cfg.user.trim())
            .putString("mqtt_pass", cfg.pass)
            .putString("mqtt_dev_id", cfg.devId.ifBlank { "oven01" })
            .apply()

        _uiState.update { it.copy(mqttConfig = cfg, mqttSyncMessage = "已儲存至手機") }

        if (syncToEsp32) {
            val ip = _uiState.value.ip.trim()
            viewModelScope.launch {
                _uiState.update { it.copy(mqttSyncMessage = "正在同步設定至 ESP32 ($ip)...") }
                repo.syncMqttToEsp32(ip, cfg)
                    .onSuccess {
                        _uiState.update { it.copy(mqttSyncMessage = "成功！手機與 ESP32 已同步雲端 MQTT 設定") }
                    }
                    .onFailure { err ->
                        _uiState.update { it.copy(mqttSyncMessage = "手機已儲存，但同步至 ESP32 失敗（請確認在區網內）：${err.message}") }
                    }
            }
        }
    }

    fun setMode(mode: String) = sendControlJson(JSONObject().put("mode", mode))

    fun adjustTopTarget(delta: Float) {
        val next = _uiState.value.status.topTarget + delta
        sendControlJson(JSONObject().put("top_target", next.toDouble()))
    }

    fun adjustBotTarget(delta: Float) {
        val next = _uiState.value.status.botTarget + delta
        sendControlJson(JSONObject().put("bot_target", next.toDouble()))
    }

    fun toggleLight() = sendControlJson(JSONObject().put("toggle_light", true))
    fun toggleFan() = sendControlJson(JSONObject().put("toggle_fan", true))
    fun toggleBulbAssist() = sendControlJson(JSONObject().put("toggle_bulb_assist", true))
    fun clearFault() = sendControlJson(JSONObject().put("clear_fault", true))

    private fun sendControlJson(obj: JSONObject) {
        viewModelScope.launch {
            val res = if (_uiState.value.channel == ConnChannel.CLOUD) {
                mqttClient.publishCommand(obj.toString())
            } else {
                repo.sendControl(_uiState.value.ip.trim(), obj)
            }
            res.onFailure { err ->
                _uiState.update { it.copy(connMessage = "指令失敗: ${err.message}") }
            }
        }
    }

    fun startCountdownSchedule(mode: String, delayMin: Int, runMin: Int) {
        val schedObj = JSONObject()
            .put("mode", mode)
            .put("delay_sec", delayMin * 60)
            .put("run_sec", runMin * 60)
        sendScheduleJson(schedObj)
    }

    fun startClockSchedule(mode: String, startHour: Int, startMin: Int, runMin: Int) {
        val schedObj = JSONObject()
            .put("mode", mode)
            .put("start_hour", startHour)
            .put("start_min", startMin)
            .put("run_sec", runMin * 60)
        sendScheduleJson(schedObj)
    }

    fun cancelSchedule() {
        sendScheduleJson(JSONObject().put("cancel", true))
    }

    private fun sendScheduleJson(schedObj: JSONObject) {
        viewModelScope.launch {
            val res = if (_uiState.value.channel == ConnChannel.CLOUD) {
                mqttClient.publishCommand(JSONObject().put("schedule", schedObj).toString())
            } else {
                repo.sendSchedule(_uiState.value.ip.trim(), schedObj)
            }
            res.onFailure { err ->
                _uiState.update { it.copy(connMessage = "預約失敗: ${err.message}") }
            }
        }
    }

    fun uploadOtaFirmware(uri: Uri) = uploadFileToEndpoint("/api/ota", uri, "無線更新韌體")
    fun uploadCustomBootAnim(uri: Uri) = uploadFileToEndpoint("/api/boot-anim", uri, "上傳開機動畫")

    private fun uploadFileToEndpoint(endpoint: String, uri: Uri, label: String) {
        val ip = _uiState.value.ip.trim()
        val resolver = getApplication<Application>().contentResolver
        viewModelScope.launch {
            _uiState.update { it.copy(otaBusy = true, otaProgress = 0, otaMessage = "$label 中，請勿斷電...") }
            val res = repo.uploadBinary(ip, endpoint, uri, resolver) { pct ->
                _uiState.update { it.copy(otaProgress = pct) }
            }
            res.onSuccess { msg ->
                _uiState.update { it.copy(otaBusy = false, otaProgress = 100, otaMessage = "成功：$msg") }
            }.onFailure { err ->
                _uiState.update { it.copy(otaBusy = false, otaMessage = "失敗：${err.message}") }
            }
        }
    }

    override fun onCleared() {
        super.onCleared()
        repo.disconnectWebSocket()
        mqttClient.disconnect()
    }
}
