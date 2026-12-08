package org.panbooru.app.theme

import androidx.compose.foundation.Canvas
import androidx.compose.foundation.layout.size
import androidx.compose.runtime.Composable
import androidx.compose.ui.Modifier
import androidx.compose.ui.geometry.CornerRadius
import androidx.compose.ui.geometry.Offset
import androidx.compose.ui.geometry.Size
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.graphics.Path
import androidx.compose.ui.graphics.StrokeCap
import androidx.compose.ui.graphics.StrokeJoin
import androidx.compose.ui.graphics.drawscope.DrawScope
import androidx.compose.ui.graphics.drawscope.Fill
import androidx.compose.ui.graphics.drawscope.Stroke
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.Dp
import androidx.compose.ui.unit.dp

/** The favorites heart (`heart` / `heart-fill` of the Qt icon set): outlined, or [filled]. */
@Composable
fun HeartIcon(filled: Boolean, color: Color, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size)) {
        val w = this.size.width
        val h = this.size.height
        val path = Path().apply {
            moveTo(w * 0.5f, h * 0.88f)
            cubicTo(w * 0.12f, h * 0.62f, w * 0.04f, h * 0.42f, w * 0.08f, h * 0.28f)
            cubicTo(w * 0.14f, h * 0.08f, w * 0.42f, h * 0.06f, w * 0.5f, h * 0.27f)
            cubicTo(w * 0.58f, h * 0.06f, w * 0.86f, h * 0.08f, w * 0.92f, h * 0.28f)
            cubicTo(w * 0.96f, h * 0.42f, w * 0.88f, h * 0.62f, w * 0.5f, h * 0.88f)
            close()
        }
        drawPath(path, color, style = if (filled) Fill else iconStroke())
    }
}

/** The saved-search bookmark (`saved`): a ribbon with a notch, outlined, or [filled]. */
@Composable
fun BookmarkIcon(filled: Boolean, color: Color, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size)) {
        val w = this.size.width
        val h = this.size.height
        val path = Path().apply {
            moveTo(w * 0.24f, h * 0.16f)
            quadraticTo(w * 0.24f, h * 0.08f, w * 0.32f, h * 0.08f)
            lineTo(w * 0.68f, h * 0.08f)
            quadraticTo(w * 0.76f, h * 0.08f, w * 0.76f, h * 0.16f)
            lineTo(w * 0.76f, h * 0.9f)
            lineTo(w * 0.5f, h * 0.7f)
            lineTo(w * 0.24f, h * 0.9f)
            close()
        }
        drawPath(path, color, style = if (filled) Fill else iconStroke())
    }
}

/** The album button (`book-image`): a book with a picture on its cover. */
@Composable
fun AlbumIcon(color: Color, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size)) {
        val w = this.size.width
        val h = this.size.height
        val stroke = iconStroke()
        drawRoundRect(color, Offset(w * 0.16f, h * 0.1f), Size(w * 0.68f, h * 0.8f), CornerRadius(w * 0.08f), style = stroke)
        drawLine(color, Offset(w * 0.3f, h * 0.1f), Offset(w * 0.3f, h * 0.9f), stroke.width, StrokeCap.Round)
        val hill = Path().apply {
            moveTo(w * 0.42f, h * 0.62f)
            lineTo(w * 0.55f, h * 0.46f)
            lineTo(w * 0.72f, h * 0.62f)
        }
        drawPath(hill, color, style = stroke)
        drawCircle(color, radius = w * 0.05f, center = Offset(w * 0.64f, h * 0.3f))
    }
}

/** Back (`arrow-left`): an arrow pointing left. Labelled "Back". */
@Composable
fun BackIcon(color: Color = PbColors.text, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size).semantics { contentDescription = "Back" }) {
        val w = this.size.width
        val h = this.size.height
        val stroke = iconStroke()
        drawLine(color, Offset(w * 0.12f, h * 0.5f), Offset(w * 0.88f, h * 0.5f), stroke.width, StrokeCap.Round)
        val head = Path().apply {
            moveTo(w * 0.45f, h * 0.16f)
            lineTo(w * 0.12f, h * 0.5f)
            lineTo(w * 0.45f, h * 0.84f)
        }
        drawPath(head, color, style = stroke)
    }
}

/** More actions (`ellipsis-vertical`): three dots in a column. Labelled "More actions". */
@Composable
fun MoreIcon(color: Color = PbColors.text, modifier: Modifier = Modifier, size: Dp = 18.dp) {
    Canvas(modifier.size(size).semantics { contentDescription = "More actions" }) {
        for (i in 0..2) drawCircle(color, radius = this.size.width * 0.09f, center = Offset(this.size.width / 2, this.size.height * (0.2f + 0.3f * i)))
    }
}

/** A pin (`pin`), marking pinned albums. */
@Composable
fun PinIcon(color: Color, modifier: Modifier = Modifier, size: Dp = 13.dp) {
    Canvas(modifier.size(size)) {
        val w = this.size.width
        val h = this.size.height
        val stroke = iconStroke()
        val body = Path().apply {
            moveTo(w * 0.35f, h * 0.1f)
            lineTo(w * 0.65f, h * 0.1f)
            lineTo(w * 0.62f, h * 0.42f)
            lineTo(w * 0.8f, h * 0.62f)
            lineTo(w * 0.2f, h * 0.62f)
            lineTo(w * 0.38f, h * 0.42f)
            close()
        }
        drawPath(body, color, style = stroke)
        drawLine(color, Offset(w * 0.5f, h * 0.62f), Offset(w * 0.5f, h * 0.92f), stroke.width, StrokeCap.Round)
    }
}

private fun DrawScope.iconStroke() = Stroke(width = 1.7.dp.toPx(), cap = StrokeCap.Round, join = StrokeJoin.Round)
