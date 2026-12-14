package com.ovenpid.app.ui

import android.app.Application
import android.content.Context
import android.net.Uri
import androidx.lifecycle.AndroidViewModel
import androidx.lifecycle.viewModelScope
import com.ovenpid.app.data.OvenRepository
import com.ovenpid.app.data.OvenStatus
import kotlinx.coroutines.flow.MutableStateFlow
import kotlinx.coroutines.flow.StateFlow
import kotlinx.coroutines.flow.asStateFlow
import kotlinx.coroutines.flow.update
import kotlinx.coroutines.launch
import org.json.JSONObject

data class OvenUiState(
    val ip: String = "192.168.4.1",
    val isConnected: Boolean = false,
    val isScanning: Boolean = false,
    val connMessage: String = "尚未連線",
    val status: OvenStatus = OvenStatus(),
    val historyTop: List<Float> = emptyList(),
    val historyBot: List<Float> = emptyList(),
    val otaBusy: Boolean = false,
    val otaProgress: Int = 0,
    val otaMessage: String = ""
)

class OvenViewModel(application: Application) : AndroidViewModel(application) {

    private val repo = OvenRepository()
    private val prefs = application.getSharedPreferences("oven_prefs", Context.MODE_PRIVATE)

    private val _uiState = MutableStateFlow(
        OvenUiState(ip = prefs.getString("last_ip", "192.168.4.1") ?: "192.168.4.1")
    )
    val uiState: StateFlow<OvenUiState> = _uiState.asStateFlow()

    init {
        // 啟動時先自動在區域網路搜尋烤箱
        discoverAndConnect()
    }

    fun updateIpInput(newIp: String) {
        _uiState.update { it.copy(ip = newIp.trim()) }
    }

    fun discoverAndConnect() {
        viewModelScope.launch {
            _uiState.update { it.copy(isScanning = true, connMessage = "正在區網自動搜尋烤箱...") }
            val res = repo.discoverOvenIp()
            res.onSuccess { foundIp ->
                saveIp(foundIp)
                _uiState.update { it.copy(ip = foundIp, isScanning = false, connMessage = "找到烤箱 $foundIp，連線中...") }
                connectToCurrentIp()
            }.onFailure {
                _uiState.update { it.copy(isScanning = false, connMessage = "未自動找到，嘗試連至 ${it.ip}") }
                connectToCurrentIp()
            }
        }
    }

    fun connectToCurrentIp() {
        val ip = _uiState.value.ip.trim()
        if (ip.isBlank()) return
        saveIp(ip)

        viewModelScope.launch {
            // 先拉取一次初始狀態與歷史曲線
            repo.fetchStatus(ip).onSuccess { st ->
                _uiState.update { it.copy(status = st, isConnected = true, connMessage = "已連線 ($ip)") }
            }
            repo.fetchHistory(ip).onSuccess { hist ->
                _uiState.update { it.copy(historyTop = hist.top, historyBot = hist.bot) }
            }

            // 建立 WebSocket 每秒即時推播
            repo.connectWebSocket(
                ip = ip,
                onConnected = {
                    _uiState.update { it.copy(isConnected = true, connMessage = "即時連線中 ($ip)") }
                },
                onStatus = { st ->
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
                },
                onDisconnected = { reason ->
                    _uiState.update { it.copy(isConnected = false, connMessage = "連線中斷: $reason") }
                }
            )
        }
    }

    private fun saveIp(ip: String) {
        prefs.edit().putString("last_ip", ip).apply()
    }

    fun setMode(mode: String) {
        sendControlJson(JSONObject().put("mode", mode))
    }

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
        val ip = _uiState.value.ip.trim()
        viewModelScope.launch {
            repo.sendControl(ip, obj).onFailure { err ->
                _uiState.update { it.copy(connMessage = "指令失敗: ${err.message}") }
            }
        }
    }

    fun startCountdownSchedule(mode: String, delayMin: Int, runMin: Int) {
        val ip = _uiState.value.ip.trim()
        val obj = JSONObject()
            .put("mode", mode)
            .put("delay_sec", delayMin * 60)
            .put("run_sec", runMin * 60)
        viewModelScope.launch {
            repo.sendSchedule(ip, obj).onFailure { err ->
                _uiState.update { it.copy(connMessage = "預約失敗: ${err.message}") }
            }
        }
    }

    fun startClockSchedule(mode: String, startHour: Int, startMin: Int, runMin: Int) {
        val ip = _uiState.value.ip.trim()
        val obj = JSONObject()
            .put("mode", mode)
            .put("start_hour", startHour)
            .put("start_min", startMin)
            .put("run_sec", runMin * 60)
        viewModelScope.launch {
            repo.sendSchedule(ip, obj).onFailure { err ->
                _uiState.update { it.copy(connMessage = "指定時間預約失敗: ${err.message}") }
            }
        }
    }

    fun cancelSchedule() {
        val ip = _uiState.value.ip.trim()
        viewModelScope.launch {
            repo.sendSchedule(ip, JSONObject().put("cancel", true))
        }
    }

    fun uploadOtaFirmware(uri: Uri) {
        uploadFileToEndpoint("/api/ota", uri, "無線更新韌體")
    }

    fun uploadCustomBootAnim(uri: Uri) {
        uploadFileToEndpoint("/api/boot-anim", uri, "上傳開機動畫")
    }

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
    }
}
