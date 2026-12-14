package com.ovenpid.app.ui

import android.net.Uri
import androidx.activity.compose.rememberLauncherForActivityResult
import androidx.activity.result.contract.ActivityResultContracts
import androidx.compose.foundation.Image
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material.icons.Icons
import androidx.compose.material.icons.filled.Build
import androidx.compose.material.icons.filled.Home
import androidx.compose.material.icons.filled.RestaurantMenu
import androidx.compose.material.icons.filled.Schedule
import androidx.compose.material3.*
import androidx.compose.runtime.*
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.res.painterResource
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.text.input.PasswordVisualTransformation
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import com.ovenpid.app.data.MqttConfig
import com.ovenpid.app.data.OvenRecipe
import com.ovenpid.app.data.OvenRecipes

private val BgDark = Color(0xFF080D16)
private val PanelBg = Color(0xFF121C2C)
private val PanelBorder = Color(0xFF243E5C)
private val Cyan = Color(0xFF00E1FF)
private val Orange = Color(0xFFFF6E1E)
private val Amber = Color(0xFFFFB928)
private val Green = Color(0xFF28E678)
private val Red = Color(0xFFFF4141)
private val TextMain = Color(0xFFF0F8FF)
private val TextSub = Color(0xFF8296AF)

@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun OvenAppScreen(vm: OvenViewModel) {
    val state by vm.uiState.collectAsState()
    var selectedTab by remember { mutableIntStateOf(0) }

    val otaPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri != null) vm.uploadOtaFirmware(uri)
    }

    val animPicker = rememberLauncherForActivityResult(
        contract = ActivityResultContracts.OpenDocument()
    ) { uri: Uri? ->
        if (uri != null) vm.uploadCustomBootAnim(uri)
    }

    Scaffold(
        containerColor = BgDark,
        topBar = {
            TopAppBar(
                title = {
                    Column {
                        Text("雙 PID 智慧烤箱", color = Cyan, fontWeight = FontWeight.Bold, fontSize = 18.sp)
                        Text(
                            text = state.connMessage,
                            color = if (state.isConnected) Green else Amber,
                            fontSize = 12.sp
                        )
                    }
                },
                actions = {
                    Button(
                        onClick = { vm.smartConnect() },
                        enabled = !state.isScanning,
                        colors = ButtonDefaults.buttonColors(
                            containerColor = if (state.isConnected) Color(0xFF145A32) else Cyan,
                            contentColor = if (state.isConnected) Color.White else Color.Black
                        ),
                        contentPadding = PaddingValues(horizontal = 12.dp, vertical = 4.dp),
                        modifier = Modifier.padding(end = 8.dp).height(34.dp)
                    ) {
                        Text(
                            text = if (state.isScanning) "連線中" else "連線",
                            fontSize = 13.sp,
                            fontWeight = FontWeight.Bold
                        )
                    }
                },
                colors = TopAppBarDefaults.topAppBarColors(containerColor = PanelBg)
            )
        },
        bottomBar = {
            NavigationBar(containerColor = PanelBg) {
                NavigationBarItem(
                    selected = selectedTab == 0,
                    onClick = { selectedTab = 0 },
                    icon = { Icon(Icons.Default.Home, contentDescription = null) },
                    label = { Text("監控") }
                )
                NavigationBarItem(
                    selected = selectedTab == 1,
                    onClick = { selectedTab = 1 },
                    icon = { Icon(Icons.Default.RestaurantMenu, contentDescription = null) },
                    label = { Text("食譜") }
                )
                NavigationBarItem(
                    selected = selectedTab == 2,
                    onClick = { selectedTab = 2 },
                    icon = { Icon(Icons.Default.Schedule, contentDescription = null) },
                    label = { Text("輔助預約") }
                )
                NavigationBarItem(
                    selected = selectedTab == 3,
                    onClick = { selectedTab = 3 },
                    icon = { Icon(Icons.Default.Build, contentDescription = null) },
                    label = { Text("裝置OTA") }
                )
            }
        }
    ) { padding ->
        Column(
            modifier = Modifier
                .fillMaxSize()
                .padding(padding)
                .verticalScroll(rememberScrollState())
                .padding(14.dp),
            verticalArrangement = Arrangement.spacedBy(12.dp)
        ) {
            // 安全鎖定全紅警報橫幅（任何分頁皆置頂顯示）
            if (state.status.mode == "fault") {
                FaultBanner(
                    faultText = state.status.faultZh,
                    onClear = { vm.clearFault() }
                )
            }

            when (selectedTab) {
                0 -> MonitorTab(state, vm)
                1 -> RecipesTab(state, vm, onStarted = { selectedTab = 0 })
                2 -> AuxScheduleTab(state, vm)
                3 -> DeviceOtaTab(
                    state = state,
                    vm = vm,
                    onPickOta = { otaPicker.launch(arrayOf("*/*")) },
                    onPickAnim = { animPicker.launch(arrayOf("*/*")) }
                )
            }
        }
    }
}

@Composable
private fun FaultBanner(faultText: String, onClear: () -> Unit) {
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(Color(0xFF441010), RoundedCornerShape(12.dp))
            .border(2.dp, Red, RoundedCornerShape(12.dp))
            .padding(12.dp)
    ) {
        Text("安全鎖定 - 已切斷 30A 總控電源", color = Red, fontWeight = FontWeight.Bold, fontSize = 15.sp)
        Spacer(modifier = Modifier.height(4.dp))
        Text(faultText, color = TextMain, fontSize = 14.sp)
        Spacer(modifier = Modifier.height(8.dp))
        Button(
            onClick = onClear,
            colors = ButtonDefaults.buttonColors(containerColor = Green, contentColor = Color.Black),
            modifier = Modifier.fillMaxWidth()
        ) {
            Text("排除異常並手動重設", fontWeight = FontWeight.Bold)
        }
    }
}

@Composable
private fun MonitorTab(state: OvenUiState, vm: OvenViewModel) {
    val st = state.status
    val step = if (st.mode == "yogurt") 1f else 5f
    var showRemoteBakeConfirm by remember { mutableStateOf(false) }

    if (showRemoteBakeConfirm) {
        AlertDialog(
            onDismissRequest = { showRemoteBakeConfirm = false },
            title = { Text("跨網遠端啟動高溫烘焙確認", color = Orange, fontWeight = FontWeight.Bold) },
            text = { Text("目前為雲端跨網連線，請確認烤箱腔體內無易燃物與塑膠容器，確定要遠端啟動高溫烘焙嗎？") },
            confirmButton = {
                Button(
                    onClick = {
                        showRemoteBakeConfirm = false
                        vm.setMode("bake")
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = Orange)
                ) { Text("確認啟動") }
            },
            dismissButton = {
                OutlinedButton(onClick = { showRemoteBakeConfirm = false }) { Text("取消") }
            }
        )
    }

    // 狀態摘要列
    Row(
        modifier = Modifier
            .fillMaxWidth()
            .background(PanelBg, RoundedCornerShape(10.dp))
            .border(1.dp, PanelBorder, RoundedCornerShape(10.dp))
            .padding(horizontal = 14.dp, vertical = 10.dp),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(
            text = (if (st.recipeName.isNotBlank()) "食譜：${st.recipeName}" else "模式：${st.modeZh}") +
                if (st.simMode) " [模擬]" else " [實機]",
            color = when (st.mode) {
                "yogurt" -> Green
                "bake" -> Orange
                "fault" -> Red
                else -> Cyan
            },
            fontWeight = FontWeight.Bold,
            fontSize = 15.sp
        )
        Text(
            text = "燈:${if (st.relayLight) "開" else "關"}  風:${if (st.relayFan) "開" else "關"}",
            color = TextSub,
            fontSize = 13.sp
        )
    }

    // 上火與下火雙獨立控制卡片
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        ZoneCard(
            title = "上火",
            temp = st.topTemp,
            target = st.topTarget,
            outputPct = st.topOutputPct,
            heating = st.topSsr,
            accent = Orange,
            onMinus = { vm.adjustTopTarget(-step) },
            onPlus = { vm.adjustTopTarget(step) },
            modifier = Modifier.weight(1f)
        )
        ZoneCard(
            title = "下火",
            temp = st.botTemp,
            target = st.botTarget,
            outputPct = st.botOutputPct,
            heating = st.botSsr,
            accent = Amber,
            onMinus = { vm.adjustBotTarget(-step) },
            onPlus = { vm.adjustBotTarget(step) },
            modifier = Modifier.weight(1f)
        )
    }

    // 主模式快速控制按鈕
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Button(
            onClick = { vm.setMode(if (st.mode == "yogurt") "standby" else "yogurt") },
            colors = ButtonDefaults.buttonColors(
                containerColor = if (st.mode == "yogurt") Red else Color(0xFF145A32),
                contentColor = Color.White
            ),
            modifier = Modifier.weight(1f).height(48.dp)
        ) {
            Text(if (st.mode == "yogurt") "停止優格" else "啟動優格", fontWeight = FontWeight.Bold)
        }

        Button(
            onClick = {
                if (st.mode == "bake") {
                    vm.setMode("standby")
                } else if (state.channel == ConnChannel.CLOUD) {
                    showRemoteBakeConfirm = true
                } else {
                    vm.setMode("bake")
                }
            },
            colors = ButtonDefaults.buttonColors(
                containerColor = if (st.mode == "bake") Red else Color(0xFF7E3A10),
                contentColor = Color.White
            ),
            modifier = Modifier.weight(1f).height(48.dp)
        ) {
            Text(if (st.mode == "bake") "停止烘焙" else "啟動烘焙", fontWeight = FontWeight.Bold)
        }
    }

    // 即時雙溫度曲線圖
    TempChartCard(
        topPoints = state.historyTop,
        botPoints = state.historyBot,
        topTarget = st.topTarget,
        botTarget = st.botTarget
    )
}

@Composable
private fun ZoneCard(
    title: String,
    temp: Float,
    target: Float,
    outputPct: Int,
    heating: Boolean,
    accent: Color,
    onMinus: () -> Unit,
    onPlus: () -> Unit,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier
            .background(PanelBg, RoundedCornerShape(12.dp))
            .border(1.dp, accent, RoundedCornerShape(12.dp))
            .padding(12.dp),
        verticalArrangement = Arrangement.spacedBy(6.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween
        ) {
            Text(title, color = accent, fontWeight = FontWeight.Bold, fontSize = 15.sp)
            Text(
                text = if (heating) "加熱中" else "待機",
                color = if (heating) Red else TextSub,
                fontSize = 12.sp
            )
        }

        Text(
            text = String.format("%.1f°C", temp),
            color = TextMain,
            fontSize = 28.sp,
            fontWeight = FontWeight.Bold
        )

        Text(
            text = "目標 ${target.toInt()}°C  |  輸出 $outputPct%",
            color = TextSub,
            fontSize = 12.sp
        )

        LinearProgressIndicator(
            progress = { (outputPct / 100f).coerceIn(0f, 1f) },
            modifier = Modifier.fillMaxWidth().height(6.dp),
            color = accent,
            trackColor = BgDark
        )

        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(8.dp)
        ) {
            OutlinedButton(onClick = onMinus, modifier = Modifier.weight(1f)) {
                Text("-", color = TextMain, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            }
            OutlinedButton(onClick = onPlus, modifier = Modifier.weight(1f)) {
                Text("+", color = TextMain, fontSize = 18.sp, fontWeight = FontWeight.Bold)
            }
        }
    }
}

@Composable
private fun RecipesTab(state: OvenUiState, vm: OvenViewModel, onStarted: () -> Unit) {
    var pickedRecipe by remember { mutableStateOf<OvenRecipe?>(null) }

    pickedRecipe?.let { r ->
        AlertDialog(
            onDismissRequest = { pickedRecipe = null },
            title = { Text("啟動食譜：${r.name}", color = Amber, fontWeight = FontWeight.Bold) },
            text = {
                Column(verticalArrangement = Arrangement.spacedBy(6.dp)) {
                    Text(r.description, color = TextMain, fontSize = 14.sp)
                    Text(
                        "上火 ${r.topTemp}°C  /  下火 ${r.botTemp}°C  /  ${r.runMinutes} 分鐘  /  風扇:${if (r.fanOn) "開" else "關"}",
                        color = Cyan,
                        fontSize = 13.sp
                    )
                    if (state.channel == ConnChannel.LAN) {
                        Text("將同步傳送食物圖片至 ESP32 螢幕顯示！", color = Green, fontSize = 12.sp)
                    } else {
                        Text("目前為雲端跨網模式，請確認烤箱內無易燃物後再啟動。", color = Orange, fontSize = 12.sp)
                    }
                }
            },
            confirmButton = {
                Button(
                    onClick = {
                        vm.applyRecipe(r)
                        pickedRecipe = null
                        onStarted()
                    },
                    colors = ButtonDefaults.buttonColors(containerColor = Green, contentColor = Color.Black)
                ) { Text("一鍵啟動", fontWeight = FontWeight.Bold) }
            },
            dismissButton = {
                OutlinedButton(onClick = { pickedRecipe = null }) { Text("取消") }
            }
        )
    }

    Text("精選智慧食譜（點擊卡片一鍵設定＋傳圖）", color = Cyan, fontWeight = FontWeight.Bold, fontSize = 15.sp)

    // 2 欄美食卡片牆
    val pairs = OvenRecipes.defaultList.chunked(2)
    pairs.forEach { rowItems ->
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.spacedBy(10.dp)
        ) {
            rowItems.forEach { recipe ->
                Column(
                    modifier = Modifier
                        .weight(1f)
                        .background(PanelBg, RoundedCornerShape(12.dp))
                        .border(
                            1.dp,
                            if (recipe.mode == "yogurt") Green else PanelBorder,
                            RoundedCornerShape(12.dp)
                        )
                        .clickable { pickedRecipe = recipe }
                        .padding(10.dp),
                    horizontalAlignment = Alignment.CenterHorizontally,
                    verticalArrangement = Arrangement.spacedBy(6.dp)
                ) {
                    Image(
                        painter = painterResource(id = recipe.imageRes),
                        contentDescription = recipe.name,
                        contentScale = ContentScale.Crop,
                        modifier = Modifier
                            .size(96.dp)
                            .clip(RoundedCornerShape(10.dp))
                    )
                    Text(recipe.name, color = TextMain, fontWeight = FontWeight.Bold, fontSize = 15.sp)
                    Text(
                        "${recipe.topTemp}/${recipe.botTemp}°C · ${recipe.runMinutes}分",
                        color = Amber,
                        fontSize = 12.sp
                    )
                }
            }
            if (rowItems.size == 1) {
                Spacer(modifier = Modifier.weight(1f))
            }
        }
    }
}

@Composable
private fun AuxScheduleTab(state: OvenUiState, vm: OvenViewModel) {
    val st = state.status
    var schedMode by remember { mutableStateOf("yogurt") }
    var useClockTime by remember { mutableStateOf(false) }
    var delayMinStr by remember { mutableStateOf("0") }
    var startHourStr by remember { mutableStateOf("07") }
    var startMinStr by remember { mutableStateOf("00") }
    var runMinStr by remember { mutableStateOf("480") }

    // 輔助開關卡片
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(PanelBg, RoundedCornerShape(12.dp))
            .border(1.dp, PanelBorder, RoundedCornerShape(12.dp))
            .padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Text("輔助繼電器與優格保溫", color = Cyan, fontWeight = FontWeight.Bold, fontSize = 15.sp)

        AuxSwitchRow("烤箱內部照明燈", st.relayLight) { vm.toggleLight() }
        AuxSwitchRow("循環均溫風扇", st.relayFan) { vm.toggleFan() }
        AuxSwitchRow("優格模式：傳統燈泡微幅保溫", st.yogurtBulbAssist) { vm.toggleBulbAssist() }
    }

    // 智慧雙軌預約卡片
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(PanelBg, RoundedCornerShape(12.dp))
            .border(1.dp, PanelBorder, RoundedCornerShape(12.dp))
            .padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Text("智慧雙軌預約定時", color = Cyan, fontWeight = FontWeight.Bold, fontSize = 15.sp)

        val schedText = when (st.schedState) {
            1 -> "等待啟動中：剩餘 ${st.schedDelaySec / 60} 分 ${st.schedDelaySec % 60} 秒"
            2 -> "運轉倒數中：剩餘 ${st.schedRunSec / 60} 分 ${st.schedRunSec % 60} 秒"
            else -> "目前未啟用預約"
        }
        Text(schedText, color = Amber, fontSize = 13.sp)

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(
                selected = schedMode == "yogurt",
                onClick = { schedMode = "yogurt"; runMinStr = "480" },
                label = { Text("優格發酵") }
            )
            FilterChip(
                selected = schedMode == "bake",
                onClick = { schedMode = "bake"; runMinStr = "30" },
                label = { Text("一般烘焙") }
            )
        }

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            FilterChip(
                selected = !useClockTime,
                onClick = { useClockTime = false },
                label = { Text("倒數延遲啟動") }
            )
            FilterChip(
                selected = useClockTime,
                onClick = { useClockTime = true },
                label = { Text(if (st.timeSynced) "指定時間(已校時)" else "指定時間(需校時)") }
            )
        }

        if (!useClockTime) {
            OutlinedTextField(
                value = delayMinStr,
                onValueChange = { delayMinStr = it.filter(Char::isDigit) },
                label = { Text("延遲幾分鐘後啟動（0 = 立即啟動）") },
                singleLine = true,
                modifier = Modifier.fillMaxWidth()
            )
        } else {
            Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
                OutlinedTextField(
                    value = startHourStr,
                    onValueChange = { startHourStr = it.filter(Char::isDigit).take(2) },
                    label = { Text("啟動小時 (0-23)") },
                    singleLine = true,
                    modifier = Modifier.weight(1f)
                )
                OutlinedTextField(
                    value = startMinStr,
                    onValueChange = { startMinStr = it.filter(Char::isDigit).take(2) },
                    label = { Text("啟動分鐘 (0-59)") },
                    singleLine = true,
                    modifier = Modifier.weight(1f)
                )
            }
        }

        OutlinedTextField(
            value = runMinStr,
            onValueChange = { runMinStr = it.filter(Char::isDigit) },
            label = { Text("運轉時間（分鐘，結束自動切斷總電源）") },
            singleLine = true,
            modifier = Modifier.fillMaxWidth()
        )

        Row(horizontalArrangement = Arrangement.spacedBy(10.dp)) {
            Button(
                onClick = {
                    val runMin = runMinStr.toIntOrNull() ?: 60
                    if (!useClockTime) {
                        vm.startCountdownSchedule(schedMode, delayMinStr.toIntOrNull() ?: 0, runMin)
                    } else {
                        vm.startClockSchedule(
                            schedMode,
                            (startHourStr.toIntOrNull() ?: 7).coerceIn(0, 23),
                            (startMinStr.toIntOrNull() ?: 0).coerceIn(0, 59),
                            runMin
                        )
                    }
                },
                colors = ButtonDefaults.buttonColors(containerColor = Green, contentColor = Color.Black),
                modifier = Modifier.weight(1f)
            ) {
                Text("啟動預約", fontWeight = FontWeight.Bold)
            }
            OutlinedButton(
                onClick = { vm.cancelSchedule() },
                modifier = Modifier.weight(1f)
            ) {
                Text("取消預約", color = Red)
            }
        }
    }
}

@Composable
private fun AuxSwitchRow(label: String, checked: Boolean, onToggle: () -> Unit) {
    Row(
        modifier = Modifier.fillMaxWidth(),
        horizontalArrangement = Arrangement.SpaceBetween,
        verticalAlignment = Alignment.CenterVertically
    ) {
        Text(label, color = TextMain, fontSize = 14.sp)
        Switch(checked = checked, onCheckedChange = { onToggle() })
    }
}

@Composable
private fun DeviceOtaTab(
    state: OvenUiState,
    vm: OvenViewModel,
    onPickOta: () -> Unit,
    onPickAnim: () -> Unit
) {
    // 連線設定卡片
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(PanelBg, RoundedCornerShape(12.dp))
            .border(1.dp, PanelBorder, RoundedCornerShape(12.dp))
            .padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Text("ESP32 連線設定", color = Cyan, fontWeight = FontWeight.Bold, fontSize = 15.sp)

        OutlinedTextField(
            value = state.ip,
            onValueChange = { vm.updateIpInput(it) },
            label = { Text("ESP32 區域網路 IP 位址") },
            singleLine = true,
            modifier = Modifier.fillMaxWidth()
        )

        Button(
            onClick = { vm.smartConnect() },
            enabled = !state.isScanning,
            colors = ButtonDefaults.buttonColors(containerColor = Cyan, contentColor = Color.Black),
            modifier = Modifier.fillMaxWidth().height(44.dp)
        ) {
            Text("一鍵智慧連線（有區網走 Wi-Fi，無則秒切雲端）", fontWeight = FontWeight.Bold)
        }

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedButton(
                onClick = { vm.connectToCurrentIp() },
                modifier = Modifier.weight(1f)
            ) {
                Text("強制連區網 IP", color = TextMain)
            }
            OutlinedButton(
                onClick = { vm.connectCloud() },
                modifier = Modifier.weight(1f)
            ) {
                Text("強制連雲端", color = Green)
            }
        }

        Text("韌體版本：${state.status.fwVersion}", color = TextSub, fontSize = 13.sp)
        Text("SNTP 校時：${if (state.status.timeSynced) "已同步台灣時間" else "未校時"}", color = TextSub, fontSize = 13.sp)
    }

    // 雲端 MQTT TLS 跨網設定卡片（例如免費 HiveMQ Cloud / EMQX Cloud）
    var mqHost by remember(state.mqttConfig.host) { mutableStateOf(state.mqttConfig.host) }
    var mqPort by remember(state.mqttConfig.port) { mutableStateOf(state.mqttConfig.port.toString()) }
    var mqUser by remember(state.mqttConfig.user) { mutableStateOf(state.mqttConfig.user) }
    var mqPass by remember(state.mqttConfig.pass) { mutableStateOf(state.mqttConfig.pass) }
    var mqDevId by remember(state.mqttConfig.devId) { mutableStateOf(state.mqttConfig.devId) }

    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(PanelBg, RoundedCornerShape(12.dp))
            .border(1.dp, Green, RoundedCornerShape(12.dp))
            .padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(8.dp)
    ) {
        Text("雲端跨網連線 (MQTT TLS 8883)", color = Green, fontWeight = FontWeight.Bold, fontSize = 15.sp)
        Text(
            "填入免費 HiveMQ Cloud / EMQX Cloud 帳密後，在家按「一鍵同步至 ESP32」，出門 4G/5G 即可自動跨網監控！",
            color = TextSub,
            fontSize = 12.sp
        )

        OutlinedTextField(
            value = mqHost,
            onValueChange = { mqHost = it.trim() },
            label = { Text("MQTT Broker 主機 (例: xxx.s1.eu.hivemq.cloud)") },
            singleLine = true,
            modifier = Modifier.fillMaxWidth()
        )
        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            OutlinedTextField(
                value = mqPort,
                onValueChange = { mqPort = it.filter(Char::isDigit) },
                label = { Text("TLS Port") },
                singleLine = true,
                modifier = Modifier.weight(1f)
            )
            OutlinedTextField(
                value = mqDevId,
                onValueChange = { mqDevId = it.trim() },
                label = { Text("裝置 ID") },
                singleLine = true,
                modifier = Modifier.weight(1f)
            )
        }
        OutlinedTextField(
            value = mqUser,
            onValueChange = { mqUser = it.trim() },
            label = { Text("MQTT 帳號") },
            singleLine = true,
            modifier = Modifier.fillMaxWidth()
        )
        OutlinedTextField(
            value = mqPass,
            onValueChange = { mqPass = it },
            label = { Text("MQTT 密碼") },
            visualTransformation = PasswordVisualTransformation(),
            singleLine = true,
            modifier = Modifier.fillMaxWidth()
        )

        Row(horizontalArrangement = Arrangement.spacedBy(8.dp)) {
            Button(
                onClick = {
                    val cfg = MqttConfig(mqHost, mqPort.toIntOrNull() ?: 8883, mqUser, mqPass, mqDevId.ifBlank { "oven01" })
                    vm.saveAndSyncMqttConfig(cfg, syncToEsp32 = true)
                },
                colors = ButtonDefaults.buttonColors(containerColor = Green, contentColor = Color.Black),
                modifier = Modifier.weight(1f)
            ) {
                Text("同步至 ESP32", fontWeight = FontWeight.Bold)
            }
            OutlinedButton(
                onClick = {
                    val cfg = MqttConfig(mqHost, mqPort.toIntOrNull() ?: 8883, mqUser, mqPass, mqDevId.ifBlank { "oven01" })
                    vm.saveAndSyncMqttConfig(cfg, syncToEsp32 = false)
                    vm.connectCloud()
                },
                modifier = Modifier.weight(1f)
            ) {
                Text("切換雲端連線", color = Green)
            }
        }

        if (state.mqttSyncMessage.isNotBlank()) {
            Text(state.mqttSyncMessage, color = Amber, fontSize = 12.sp)
        }
    }

    // 手機 Wi-Fi OTA 無線更新卡片
    Column(
        modifier = Modifier
            .fillMaxWidth()
            .background(PanelBg, RoundedCornerShape(12.dp))
            .border(1.dp, Cyan, RoundedCornerShape(12.dp))
            .padding(14.dp),
        verticalArrangement = Arrangement.spacedBy(10.dp)
    ) {
        Text("手機無線更新韌體 (Wi-Fi OTA)", color = Cyan, fontWeight = FontWeight.Bold, fontSize = 15.sp)
        Text(
            "選擇編譯好的 oven_pid_controller.bin，直接透過 Wi-Fi 寫入雙分區並自動重啟（失敗自動回滾防變磚）。",
            color = TextSub,
            fontSize = 12.sp
        )

        Button(
            onClick = onPickOta,
            enabled = !state.otaBusy && state.isConnected && state.channel == ConnChannel.LAN,
            modifier = Modifier.fillMaxWidth()
        ) {
            Text(
                if (state.channel == ConnChannel.LAN) "選擇 .bin 韌體並開始無線更新" else "OTA 更新請於家用區網內進行",
                fontWeight = FontWeight.Bold
            )
        }

        OutlinedButton(
            onClick = onPickAnim,
            enabled = !state.otaBusy && state.isConnected && state.channel == ConnChannel.LAN,
            modifier = Modifier.fillMaxWidth()
        ) {
            Text("預留：上傳自訂開機動畫 (.bin)", color = Amber)
        }

        if (state.otaBusy) {
            LinearProgressIndicator(
                progress = { state.otaProgress / 100f },
                modifier = Modifier.fillMaxWidth().height(8.dp),
                color = Green
            )
            Text("上傳進度：${state.otaProgress}%", color = Green, fontSize = 12.sp)
        }

        if (state.otaMessage.isNotBlank()) {
            Text(state.otaMessage, color = Amber, fontSize = 13.sp)
        }
    }
}
