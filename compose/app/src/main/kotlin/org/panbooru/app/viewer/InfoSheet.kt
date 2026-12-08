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
import androidx.compose.ui.Modifier
import androidx.compose.ui.unit.dp
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.source.Post
import java.text.DateFormat
import java.util.Date

/** Post details and its tags. Tapping a tag searches it (the tag action matrix is Milestone 4). */
@OptIn(ExperimentalMaterial3Api::class)
@Composable
fun InfoSheet(post: Post, onTag: (String) -> Unit, onDismiss: () -> Unit) {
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
                add(post.rating.replaceFirstChar { it.uppercase() })
                post.score?.let { add("Score $it") }
                post.postedAtMs?.let { add(DateFormat.getDateInstance(DateFormat.MEDIUM).format(Date(it))) }
            }
            Text(facts.joinToString("   "), color = PbColors.textMuted)
            Text("Tags", style = MaterialTheme.typography.titleMedium)
            FlowRow(horizontalArrangement = Arrangement.spacedBy(6.dp), verticalArrangement = Arrangement.spacedBy(6.dp)) {
                for (tag in post.tags) {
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
