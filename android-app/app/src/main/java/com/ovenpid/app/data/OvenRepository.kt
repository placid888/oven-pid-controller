package com.ovenpid.app.data

import android.content.ContentResolver
import android.content.res.Resources
import android.graphics.Bitmap
import android.graphics.BitmapFactory
import android.net.Uri
import kotlinx.coroutines.Dispatchers
import kotlinx.coroutines.withContext
import okhttp3.MediaType.Companion.toMediaType
import okhttp3.OkHttpClient
import okhttp3.Request
import okhttp3.RequestBody
import okhttp3.RequestBody.Companion.toRequestBody
import okhttp3.Response
import okhttp3.WebSocket
import okhttp3.WebSocketListener
import okio.BufferedSink
import org.json.JSONObject
import java.net.DatagramPacket
import java.net.DatagramSocket
import java.net.InetAddress
import java.util.concurrent.TimeUnit

/**
 * ESP32 烤箱區域網路通訊層：
 * 1. UDP Port 4210 自動探索烤箱 IP
 * 2. WebSocket (/ws) 每秒即時推播狀態
 * 3. HTTP REST API 控制、歷史曲線、智慧雙軌預約
 * 4. 串流上傳 .bin 進行手機 Wi-Fi OTA 無線更新
 */
class OvenRepository {

    private val client: OkHttpClient = OkHttpClient.Builder()
        .connectTimeout(5, TimeUnit.SECONDS)
        .readTimeout(60, TimeUnit.SECONDS)
        .writeTimeout(120, TimeUnit.SECONDS)
        .pingInterval(15, TimeUnit.SECONDS)
        .build()

    /* 快速探測專用短逾時 Client（1.2 秒判斷是否在自家區網，避免在外面 Wi-Fi 久等） */
    private val fastProbeClient: OkHttpClient = OkHttpClient.Builder()
        .connectTimeout(1200, TimeUnit.MILLISECONDS)
        .readTimeout(1200, TimeUnit.MILLISECONDS)
        .build()

    private val jsonMedia = "application/json; charset=utf-8".toMediaType()
    private val binMedia = "application/octet-stream".toMediaType()

    private var activeWs: WebSocket? = null

    /**
     * 透過 UDP 廣播自動搜尋區域網路內的 ESP32 烤箱 IP（Port 4210）
     */
    suspend fun discoverOvenIp(timeoutMs: Int = 2500): Result<String> = withContext(Dispatchers.IO) {
        var socket: DatagramSocket? = null
        try {
            socket = DatagramSocket().apply {
                broadcast = true
                soTimeout = timeoutMs
            }
            val payload = "OVEN_DISCOVER".toByteArray(Charsets.UTF_8)
            val sendPkt = DatagramPacket(
                payload,
                payload.size,
                InetAddress.getByName("255.255.255.255"),
                4210
            )
            socket.send(sendPkt)

            val buf = ByteArray(256)
            val recvPkt = DatagramPacket(buf, buf.size)
            socket.receive(recvPkt)

            val respStr = String(recvPkt.data, 0, recvPkt.length, Charsets.UTF_8)
            val obj = JSONObject(respStr)
            if (obj.optString("device") == "oven-pid") {
                val rawNet = obj.optString("net", "")
                val ip = if (rawNet.startsWith("IP:")) {
                    rawNet.removePrefix("IP:")
                } else {
                    recvPkt.address.hostAddress ?: ""
                }
                if (ip.isNotBlank()) return@withContext Result.success(ip)
            }
            Result.failure(IllegalStateException("收到非預期裝置回應"))
        } catch (e: Exception) {
            Result.failure(e)
        } finally {
            socket?.close()
        }
    }

    /**
     * 建立 WebSocket 連線，每秒接收 ESP32 推送的最新狀態
     */
    fun connectWebSocket(
        ip: String,
        onConnected: () -> Unit,
        onStatus: (OvenStatus) -> Unit,
        onDisconnected: (String) -> Unit
    ) {
        disconnectWebSocket()
        val req = Request.Builder().url("ws://$ip/ws").build()
        activeWs = client.newWebSocket(req, object : WebSocketListener() {
            override fun onOpen(webSocket: WebSocket, response: Response) {
                onConnected()
            }

            override fun onMessage(webSocket: WebSocket, text: String) {
                try {
                    onStatus(OvenStatus.fromJson(text))
                } catch (_: Exception) {
                    // 忽略單筆格式異常，避免中斷連線
                }
            }

            override fun onFailure(webSocket: WebSocket, t: Throwable, response: Response?) {
                onDisconnected(t.message ?: "連線中斷")
            }

            override fun onClosed(webSocket: WebSocket, code: Int, reason: String) {
                onDisconnected(if (reason.isNotBlank()) reason else "已中斷")
            }
        })
    }

    fun disconnectWebSocket() {
        activeWs?.close(1000, "client_close")
        activeWs = null
    }

    suspend fun fetchStatus(ip: String, fastProbe: Boolean = false): Result<OvenStatus> = withContext(Dispatchers.IO) {
        try {
            val req = Request.Builder().url("http://$ip/api/status").get().build()
            val c = if (fastProbe) fastProbeClient else client
            c.newCall(req).execute().use { resp ->
                if (!resp.isSuccessful) return@withContext Result.failure(Exception("HTTP ${resp.code}"))
                val body = resp.body?.string() ?: return@withContext Result.failure(Exception("Empty body"))
                Result.success(OvenStatus.fromJson(body))
            }
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    suspend fun fetchHistory(ip: String): Result<TempHistory> = withContext(Dispatchers.IO) {
        try {
            val req = Request.Builder().url("http://$ip/api/history").get().build()
            client.newCall(req).execute().use { resp ->
                if (!resp.isSuccessful) return@withContext Result.failure(Exception("HTTP ${resp.code}"))
                val body = resp.body?.string() ?: return@withContext Result.failure(Exception("Empty body"))
                val obj = JSONObject(body)
                val topArr = obj.optJSONArray("top")
                val botArr = obj.optJSONArray("bot")
                val topList = buildList {
                    if (topArr != null) {
                        for (i in 0 until topArr.length()) add(topArr.optDouble(i, 0.0).toFloat())
                    }
                }
                val botList = buildList {
                    if (botArr != null) {
                        for (i in 0 until botArr.length()) add(botArr.optDouble(i, 0.0).toFloat())
                    }
                }
                Result.success(TempHistory(topList, botList))
            }
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    suspend fun sendControl(ip: String, payload: JSONObject): Result<Unit> = withContext(Dispatchers.IO) {
        try {
            val req = Request.Builder()
                .url("http://$ip/api/control")
                .post(payload.toString().toRequestBody(jsonMedia))
                .build()
            client.newCall(req).execute().use { resp ->
                if (resp.isSuccessful) Result.success(Unit)
                else Result.failure(Exception("HTTP ${resp.code}"))
            }
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    suspend fun sendSchedule(ip: String, payload: JSONObject): Result<Unit> = withContext(Dispatchers.IO) {
        try {
            val req = Request.Builder()
                .url("http://$ip/api/schedule")
                .post(payload.toString().toRequestBody(jsonMedia))
                .build()
            client.newCall(req).execute().use { resp ->
                if (resp.isSuccessful) Result.success(Unit)
                else Result.failure(Exception("HTTP ${resp.code}"))
            }
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    /**
     * 在區網內一鍵將雲端 MQTT 帳密同步儲存到 ESP32 NVS
     */
    suspend fun syncMqttToEsp32(ip: String, cfg: MqttConfig): Result<Unit> = withContext(Dispatchers.IO) {
        try {
            val body = JSONObject()
                .put("host", cfg.host.trim())
                .put("port", cfg.port)
                .put("user", cfg.user.trim())
                .put("pass", cfg.pass)
                .put("dev_id", cfg.devId.ifBlank { "oven01" })
            val req = Request.Builder()
                .url("http://$ip/api/mqtt")
                .post(body.toString().toRequestBody(jsonMedia))
                .build()
            client.newCall(req).execute().use { resp ->
                if (resp.isSuccessful) Result.success(Unit)
                else Result.failure(Exception("HTTP ${resp.code}"))
            }
        } catch (e: Exception) {
            Result.failure(e)
        }
    }

    /**
     * 將食譜 Drawable 插畫縮放並轉為 80x80 大端序 RGB565（12.8 KB）
     */
    suspend fun encodeRecipeImageRgb565(resources: Resources, drawableResId: Int): Result<ByteArray> =
        withContext(Dispatchers.IO) {
            try {
                val src = BitmapFactory.decodeResource(resources, drawableResId)
                    ?: return@withContext Result.failure(Exception("無法載入食譜圖片"))
                val scaled = Bitmap.createScaledBitmap(src, 80, 80, true)
                val pixels = IntArray(80 * 80)
                scaled.getPixels(pixels, 0, 80, 0, 0, 80, 80)

                val out = ByteArray(80 * 80 * 2)
                for (i in pixels.indices) {
                    val c = pixels[i]
                    val r = (c shr 16) and 0xFF
                    val g = (c shr 8) and 0xFF
                    val b = c and 0xFF
                    val rgb565 = ((r and 0xF8) shl 8) or ((g and 0xFC) shl 3) or (b shr 3)
                    out[i * 2] = ((rgb565 shr 8) and 0xFF).toByte()
                    out[i * 2 + 1] = (rgb565 and 0xFF).toByte()
                }
                if (scaled != src) scaled.recycle()
                src.recycle()
                Result.success(out)
            } catch (e: Exception) {
                Result.failure(e)
            }
        }

    /**
     * 透過區網 HTTP 上傳 80x80 RGB565 食譜圖片至 ESP32
     */
    suspend fun uploadRecipeImageBytes(ip: String, rgb565Bytes: ByteArray): Result<Unit> =
        withContext(Dispatchers.IO) {
            try {
                val req = Request.Builder()
                    .url("http://$ip/api/recipe-img")
                    .post(rgb565Bytes.toRequestBody(binMedia))
                    .build()
                client.newCall(req).execute().use { resp ->
                    if (resp.isSuccessful) Result.success(Unit)
                    else Result.failure(Exception("HTTP ${resp.code}"))
                }
            } catch (e: Exception) {
                Result.failure(e)
            }
        }

    /**
     * 串流上傳 .bin 檔案至 ESP32（支援 /api/ota 韌體更新與 /api/boot-anim 自訂開機動畫）
     */
    suspend fun uploadBinary(
        ip: String,
        endpoint: String,
        uri: Uri,
        contentResolver: ContentResolver,
        onProgress: (Int) -> Unit
    ): Result<String> = withContext(Dispatchers.IO) {
        try {
            val bytes = contentResolver.openInputStream(uri)?.use { it.readBytes() }
                ?: return@withContext Result.failure(Exception("無法讀取檔案"))
            if (bytes.isEmpty()) {
                return@withContext Result.failure(Exception("檔案為空"))
            }

            val total = bytes.size.toLong()
            val body = object : RequestBody() {
                override fun contentType() = binMedia
                override fun contentLength() = total
                override fun writeTo(sink: BufferedSink) {
                    var offset = 0
                    val chunkSize = 4096
                    while (offset < bytes.size) {
                        val len = minOf(chunkSize, bytes.size - offset)
                        sink.write(bytes, offset, len)
                        offset += len
                        val pct = ((offset.toLong() * 100L) / total).toInt()
                        onProgress(pct)
                    }
                }
            }

            val req = Request.Builder()
                .url("http://$ip$endpoint")
                .post(body)
                .build()

            client.newCall(req).execute().use { resp ->
                val text = resp.body?.string().orEmpty()
                if (resp.isSuccessful) Result.success(text.ifBlank { "上傳完成" })
                else Result.failure(Exception("HTTP ${resp.code}: $text"))
            }
        } catch (e: Exception) {
            Result.failure(e)
        }
    }
}
