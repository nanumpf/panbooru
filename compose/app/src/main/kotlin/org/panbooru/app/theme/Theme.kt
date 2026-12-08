package org.panbooru.app.theme

import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Typography
import androidx.compose.material3.darkColorScheme
import androidx.compose.runtime.Composable
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.text.TextStyle
import androidx.compose.ui.text.font.FontWeight
import androidx.compose.ui.unit.em
import androidx.compose.ui.unit.sp

/** The Qt app's palette (src/app/qml/Theme.qml). */
object PbColors {
    val background = Color(0xFF0C0D10)
    val text = Color(0xFFDDDDE3)
    val textDim = Color(0xFF9A9AA6)
    val textMuted = Color(0xFF8F99AA)
    val textFaint = Color(0xFF717A8B)
    val focus = Color(0xFFA4BBDF)
    val red = Color(0xFFEB8492)
    val green = Color(0xFF99C8A3)
    val blue = Color(0xFF8FB5E5)
    val popupBg = Color(0xFF1C2028)
    val popupBorder = Color(0xFF363C49)
    val popupActive = Color(0xFF354259)
    val separator = Color(0xFF343C48)
    val dialogBg = Color(0xFF191E28)
    val fieldBg = Color(0xFF10141D)
    val fieldBorder = Color(0xFF343D4D)
    val toolbarBg = Color(0xFF22262E)
    val tileBg = Color(0xFF191E25)
    val glassBg = Color(0xFF14171B)
    val buttonBg = Color(0xFF2C3442)
    val primaryBg = Color(0xFFC4D0E4)
    val primaryText = Color(0xFF182032)
    val accent = Color(0xFFBCC9E4)
    val trackBg = Color(0xFF2C3442)
}

/** Theme.fontSize 13 with lineHeight 1.45. */
private val body = TextStyle(fontSize = 13.sp, lineHeight = 1.45.em, color = PbColors.text)

@Composable
fun PanbooruTheme(content: @Composable () -> Unit) {
    MaterialTheme(
        colorScheme = darkColorScheme(
            primary = PbColors.primaryBg,
            onPrimary = PbColors.primaryText,
            secondary = PbColors.accent,
            background = PbColors.background,
            onBackground = PbColors.text,
            surface = PbColors.background,
            onSurface = PbColors.text,
            surfaceVariant = PbColors.fieldBg,
            onSurfaceVariant = PbColors.textDim,
            surfaceContainerLowest = PbColors.background,
            surfaceContainerLow = PbColors.dialogBg,
            surfaceContainer = PbColors.popupBg,
            surfaceContainerHigh = PbColors.popupBg,
            surfaceContainerHighest = PbColors.toolbarBg,
            secondaryContainer = PbColors.popupActive,
            onSecondaryContainer = PbColors.text,
            outline = PbColors.fieldBorder,
            outlineVariant = PbColors.separator,
            error = PbColors.red,
            inverseSurface = PbColors.popupBg,
            inverseOnSurface = PbColors.text,
        ),
        typography = Typography(
            bodyLarge = body.copy(fontSize = 15.sp),
            bodyMedium = body,
            bodySmall = body.copy(fontSize = 11.sp, color = PbColors.textMuted),
            labelLarge = body.copy(fontWeight = FontWeight.Medium),
            titleMedium = body.copy(fontSize = 15.sp, fontWeight = FontWeight.SemiBold),
            titleLarge = body.copy(fontSize = 20.sp, fontWeight = FontWeight.SemiBold),
        ),
        content = content,
    )
}
