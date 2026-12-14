package com.ovenpid.app.data

import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import org.eclipse.paho.client.mqttv3.IMqttDeliveryToken
import org.eclipse.paho.client.mqttv3.MqttCallbackExtended
import org.eclipse.paho.client.mqttv3.MqttClient
import org.eclipse.paho.client.mqttv3.MqttConnectOptions
import org.eclipse.paho.client.mqttv3.MqttMessage
import org.eclipse.paho.client.mqttv3.persist.MemoryPersistence
import java.util.UUID

data class MqttConfig(
    val host: String = "",
    val port: Int = 8883,
    val user: String = "",
    val pass: String = "",
    val devId: String = "oven01"
)

/**
 * 雲端 MQTT TLS 加密連線客戶端（供手機 4G/5G 跨網路監控與控制 ESP32 烤箱）
 */
class MqttCloudClient {

    private var client: MqttClient? = null
    private var topicCmd: String = "oven/oven01/cmd"
    private var topicStatus: String = "oven/oven01/status"
    private var topicImg: String = "oven/oven01/img"

    suspend fun connect(
        cfg: MqttConfig,
        onConnected: () -> Unit,
        onStatus: (OvenStatus) -> Unit,
        onDisconnected: (String) -> Unit
    ): Result<Unit> = withContext(Dispatchers.IO) {
        disconnect()
        if (cfg.host.isBlank()) {
            return@withContext Result.failure(IllegalArgumentException("尚未設定 MQTT 主機"))
        }

        try {
            val dev = cfg.devId.ifBlank { "oven01" }
            topicStatus = "oven/$dev/status"
            topicCmd = "oven/$dev/cmd"
            topicImg = "oven/$dev/img"

            val brokerUri = "ssl://${cfg.host.trim()}:${cfg.port}"
            val clientId = "oven-android-${UUID.randomUUID().toString().take(8)}"
            val c = MqttClient(brokerUri, clientId, MemoryPersistence())

            c.setCallback(object : MqttCallbackExtended {
                override fun connectComplete(reconnect: Boolean, serverURI: String?) {
                    try {
                        c.subscribe(topicStatus, 0)
                    } catch (_: Exception) {
                    }
                    onConnected()
                }

                override fun connectionLost(cause: Throwable?) {
                    onDisconnected(cause?.message ?: "雲端連線中斷")
                }

                override fun messageArrived(topic: String?, message: MqttMessage?) {
                    val text = message?.payload?.toString(Charsets.UTF_8) ?: return
                    try {
                        onStatus(OvenStatus.fromJson(text))
                    } catch (_: Exception) {
                    }
                }

                override fun deliveryComplete(token: IMqttDeliveryToken?) = Unit
            })

            val opts = MqttConnectOptions().apply {
                isCleanSession = true
                isAutomaticReconnect = true
                connectionTimeout = 10
                keepAliveInterval = 30
                if (cfg.user.isNotBlank()) userName = cfg.user
                if (cfg.pass.isNotBlank()) password = cfg.pass.toCharArray()
            }

            c.connect(opts)
            c.subscribe(topicStatus, 0)
            client = c
            onConnected()
            Result.success(Unit)
        } catch (e: Exception) {
            onDisconnected(e.message ?: "雲端連線失敗")
            Result.failure(e)
        }
    }

    suspend fun publishCommand(jsonStr: String): Result<Unit> = withContext(Dispatchers.IO) {
        try {
            val c = client
            if (c == null || !c.isConnected) {
                return@withContext Result.failure(IllegalStateException("雲端 MQTT 尚未連線"))
            }
            val msg = MqttMessage(jsonStr.toByteArray(Charsets.UTF_8)).apply { qos = 1 }
            c.publish(topicCmd, msg)
            Result.success(Unit)
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    /**
     * 透過雲端 MQTT 傳送 80x80 RGB565 食譜二進位圖片（12.8 KB）
     */
    suspend fun publishRecipeImage(rgb565Bytes: ByteArray): Result<Unit> = withContext(Dispatchers.IO) {
        try {
            val c = client
            if (c == null || !c.isConnected) {
                return@withContext Result.failure(IllegalStateException("雲端 MQTT 尚未連線"))
            }
            val msg = MqttMessage(rgb565Bytes).apply { qos = 0 }
            c.publish(topicImg, msg)
            Result.success(Unit)
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    fun disconnect() {
        try {
            client?.let {
                if (it.isConnected) it.disconnectForcibly(500, 500)
                it.close()
            }
        } catch (_: Exception) {
        }
        client = null
    }
}
