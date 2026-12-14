package com.ovenpid.app.ui

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.layout.*
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import kotlin.math.max
import kotlin.math.min

private val ChartBg = Color(0xFF121C2C)
private val ChartBorder = Color(0xFF243E5C)
private val ChartGrid = Color(0xFF1F3147)
private val TopColor = Color(0xFFFF6E1E)
private val BotColor = Color(0xFFFFB928)

/**
 * 即時上火／下火雙溫度曲線圖（Jetpack Compose Canvas 原生繪製）
 */
@Composable
fun TempChartCard(
    topPoints: List<Float>,
    botPoints: List<Float>,
    topTarget: Float,
    botTarget: Float,
    modifier: Modifier = Modifier
) {
    Column(
        modifier = modifier
            .fillMaxWidth()
            .background(ChartBg, RoundedCornerShape(12.dp))
            .border(1.dp, ChartBorder, RoundedCornerShape(12.dp))
            .padding(12.dp)
    ) {
        Row(
            modifier = Modifier.fillMaxWidth(),
            horizontalArrangement = Arrangement.SpaceBetween,
            verticalAlignment = Alignment.CenterVertically
        ) {
            Text(
                text = "即時溫度曲線",
                color = Color(0xFF00E1FF),
                fontSize = 14.sp,
                fontWeight = FontWeight.Bold
            )
            Row(horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                Text("● 上火", color = TopColor, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
                Text("● 下火", color = BotColor, fontSize = 12.sp, fontWeight = FontWeight.SemiBold)
            }
        }

        Spacer(modifier = Modifier.height(8.dp))

        val allVals = topPoints + botPoints + listOf(topTarget, botTarget)
        val minVal = max(0f, (allVals.minOrNull() ?: 20f) - 5f)
        val maxVal = max(minVal + 15f, (allVals.maxOrNull() ?: 60f) + 5f)

        Box(
            modifier = Modifier
                .fillMaxWidth()
                .height(150.dp)
        ) {
            Canvas(modifier = Modifier.fillMaxSize()) {
                val w = size.width
                val h = size.height
                val span = max(1f, maxVal - minVal)

                // 繪製 4 條水平參考網格線
                for (i in 0..3) {
                    val y = h * i / 3f
                    drawLine(ChartGrid, Offset(0f, y), Offset(w, y), strokeWidth = 1.5f)
                }

                fun mapY(temp: Float): Float {
                    val norm = ((temp - minVal) / span).coerceIn(0f, 1f)
                    return h - norm * h
                }

                // 繪製目標參考線（半透明）
                val tgtY = mapY(botTarget)
                drawLine(
                    color = Color(0x5500E1FF),
                    start = Offset(0f, tgtY),
                    end = Offset(w, tgtY),
                    strokeWidth = 2f
                )

                fun drawCurve(points: List<Float>, color: Color) {
                    if (points.size < 2) return
                    val path = Path()
                    val stepX = w / max(1, points.size - 1)
                    points.forEachIndexed { idx, temp ->
                        val px = idx * stepX
                        val py = mapY(temp)
                        if (idx == 0) path.moveTo(px, py) else path.lineTo(px, py)
                    }
                    drawPath(
                        path = path,
                        color = color,
                        style = Stroke(width = 4f, cap = StrokeCap.Round)
                    )
                }

                drawCurve(topPoints, TopColor)
                drawCurve(botPoints, BotColor)
            }

            // 左側上下界溫度標籤
            Text(
                text = "${maxVal.toInt()}°C",
                color = Color(0xFF8296AF),
                fontSize = 10.sp,
                modifier = Modifier.align(Alignment.TopStart)
            )
            Text(
                text = "${minVal.toInt()}°C",
                color = Color(0xFF8296AF),
                fontSize = 10.sp,
                modifier = Modifier.align(Alignment.BottomStart)
            )
        }
    }
}
