package com.ovenpid.app.data

import androidx.annotation.DrawableRes
import com.ovenpid.app.R

/**
 * 食譜資料結構（預留未來由使用者自訂新增與編輯的彈性）
 */
data class OvenRecipe(
    val id: String,
    val name: String,
    val mode: String,           /* "yogurt" 或 "bake" */
    val topTemp: Int,
    val botTemp: Int,
    val runMinutes: Int,
    val fanOn: Boolean,
    val description: String,
    @DrawableRes val imageRes: Int
)

/**
 * 內建 10 道精選食譜（之後可直接擴充或載入使用者自訂清單）
 */
object OvenRecipes {
    val defaultList: List<OvenRecipe> = listOf(
        OvenRecipe("yogurt", "自製優格", "yogurt", 42, 42, 480, true, "8小時低溫防過衝發酵", R.drawable.recipe_yogurt),
        OvenRecipe("chicken", "香烤全雞", "bake", 190, 180, 50, true, "外皮金黃酥脆、鎖住肉汁", R.drawable.recipe_chicken),
        OvenRecipe("fish", "鹽烤鮮魚", "bake", 200, 190, 20, true, "高溫鎖鮮、魚皮焦香", R.drawable.recipe_fish),
        OvenRecipe("cake", "戚風蛋糕", "bake", 160, 150, 35, false, "溫和受熱、關風扇防裂", R.drawable.recipe_cake),
        OvenRecipe("steak", "厚切牛排", "bake", 220, 210, 12, true, "高溫梅納反應、鮮嫩多汁", R.drawable.recipe_steak),
        OvenRecipe("sweet_bread", "台式甜麵包", "bake", 180, 170, 18, false, "鬆軟保濕、金黃上色", R.drawable.recipe_sweet_bread),
        OvenRecipe("sourdough", "歐式鄉村麵包", "bake", 220, 210, 30, false, "高溫酥脆外皮、組織Q彈", R.drawable.recipe_sourdough),
        OvenRecipe("nuts", "低溫烤堅果", "bake", 140, 140, 25, true, "低溫均勻烘香不焦苦", R.drawable.recipe_nuts),
        OvenRecipe("sweet_potato", "黃金烤地瓜", "bake", 200, 200, 45, false, "慢烤出蜜、香甜軟糯", R.drawable.recipe_sweet_potato),
        OvenRecipe("pizza", "香脆披薩", "bake", 210, 200, 10, true, "快速融化起司、餅皮酥脆", R.drawable.recipe_pizza)
    )
}
