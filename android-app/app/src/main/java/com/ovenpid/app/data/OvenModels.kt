package com.ovenpid.app.data

import org.json.JSONObject

/**
 * 烤箱即時狀態快照（對應 ESP32 GET /api/status 與 WebSocket /ws JSON 格式）
 */
data class OvenStatus(
    val mode: String = "standby",
    val modeZh: String = "待機",
    val fault: Int = 0,
    val faultZh: String = "正常",
    val simMode: Boolean = true,
    val topTemp: Float = 26.0f,
    val botTemp: Float = 26.0f,
    val topTarget: Float = 42.0f,
    val botTarget: Float = 42.0f,
    val topOutputPct: Int = 0,
    val botOutputPct: Int = 0,
    val topSsr: Boolean = false,
    val botSsr: Boolean = false,
    val relayMain: Boolean = false,
    val relayLight: Boolean = false,
    val relayFan: Boolean = false,
    val yogurtBulbAssist: Boolean = true,
    val schedState: Int = 0,
    val schedDelaySec: Long = 0,
    val schedRunSec: Long = 0,
    val net: String = "",
    val timeSynced: Boolean = false,
    val fwVersion: String = "-",
    val recipeName: String = ""
) {
    companion object {
        fun fromJson(jsonStr: String): OvenStatus {
            val o = JSONObject(jsonStr)
            return OvenStatus(
                mode = o.optString("mode", "standby"),
                modeZh = o.optString("mode_zh", "待機"),
                fault = o.optInt("fault", 0),
                faultZh = o.optString("fault_zh", "正常"),
                simMode = o.optBoolean("sim_mode", true),
                topTemp = o.optDouble("top_temp", 26.0).toFloat(),
                botTemp = o.optDouble("bot_temp", 26.0).toFloat(),
                topTarget = o.optDouble("top_target", 42.0).toFloat(),
                botTarget = o.optDouble("bot_target", 42.0).toFloat(),
                topOutputPct = o.optInt("top_output_pct", 0),
                botOutputPct = o.optInt("bot_output_pct", 0),
                topSsr = o.optBoolean("top_ssr", false),
                botSsr = o.optBoolean("bot_ssr", false),
                relayMain = o.optBoolean("relay_main", false),
                relayLight = o.optBoolean("relay_light", false),
                relayFan = o.optBoolean("relay_fan", false),
                yogurtBulbAssist = o.optBoolean("yogurt_bulb_assist", false),
                schedState = o.optInt("sched_state", 0),
                schedDelaySec = o.optLong("sched_delay_sec", 0),
                schedRunSec = o.optLong("sched_run_sec", 0),
                net = o.optString("net", ""),
                timeSynced = o.optBoolean("time_synced", false),
                fwVersion = o.optString("fw_version", "-"),
                recipeName = o.optString("recipe_name", "")
            )
        }
    }
}

data class TempHistory(
    val top: List<Float> = emptyList(),
    val bot: List<Float> = emptyList()
)
