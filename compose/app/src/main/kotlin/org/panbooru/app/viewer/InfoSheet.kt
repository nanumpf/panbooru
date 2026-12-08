package org.panbooru.app.viewer

import androidx.compose.foundation.background
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.FlowRow
import androidx.compose.foundation.layout.navigationBarsPadding
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.rememberScrollState
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.verticalScroll
import androidx.compose.material3.ExperimentalMaterial3Api
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.ModalBottomSheet
import androidx.compose.material3.Text
import androidx.compose.material3.rememberModalBottomSheetState
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import org.panbooru.app.theme.PbColors
import org.panbooru.app.gallery.PostList
import java.text.DateFormat
import java.util.Date

/**
 * Details and tags of the post at [index] of [list]. Tapping a tag searches it (the tag action
 * matrix is Milestone 4).
 */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun InfoSheet(list: PostList, index: Int, onTag: (String) -> Unit, onDismiss: () -> Unit) {
    // The post left the list (unfavorited, removed): close instead of showing nothing.
    val post = list.infoOf(index) ?: run {
        LaunchedEffect(index) { onDismiss() }
        return
    }
    val tags = list.tagsOf(index)
    ModalBottomSheet(
        onDismissRequest = onDismiss,
        sheetState = rememberModalBottomSheetState(skipPartiallyExpanded = false),
        containerColor = PbColors.dialogBg,
    ) {
        Column(
            Modifier.verticalScroll(rememberScrollState()).padding(horizontal = 20.dp).navigationBarsPadding(),
            verticalArrangement = Arrangement.spacedBy(10.dp),
        ) {
            val facts = buildList {
                add("${post.width} × ${post.height}")
                post.rating?.takeIf { it.isNotBlank() }?.let { add(it.replaceFirstChar { c -> c.uppercase() }) }
                post.score?.let { add("Score ${formatScore(it)}") }
                post.postedAtMs?.let { add(DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(it))) }
            }
            Text(facts.joinToString("   "), color = PbColors.textMuted)
            Text("Tags", style = MaterialTheme.typography.titleMedium)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                for (tag in tags.map { it.name }) {
                    Text(
                        tag,
                        modifier = Modifier
                            .background(PbColors.buttonBg, RoundedCornerShape(14.dp))
                            .clickable(onClickLabel = "Search $tag") { onTag(tag) }
                            .padding(horizontal = 12.dp, vertical = 7.dp),
                    )
                }
            }
            Text("", modifier = Modifier.padding(bottom = 16.dp))
        }
    }
}

/** A whole score without its ".0". */
private fun formatScore(score: Double): String =
    if (score == Math.rint(score) && !score.isInfinite()) score.toLong().toString() else score.toString()
