package org.panbooru.app.explore

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.Spacer
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.height
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.shape.RoundedCornerShape
import androidx.compose.foundation.text.BasicTextField
import androidx.compose.foundation.text.KeyboardActions
import androidx.compose.foundation.text.KeyboardOptions
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.runtime.Composable
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.focus.onFocusChanged
import androidx.compose.ui.graphics.SolidColor
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.semantics.stateDescription
import androidx.compose.ui.text.TextRange
import androidx.compose.ui.text.input.ImeAction
import androidx.compose.ui.text.input.KeyboardCapitalization
import androidx.compose.ui.text.input.TextFieldValue
import androidx.compose.ui.unit.dp
import androidx.compose.ui.unit.sp
import org.panbooru.app.SearchBarPosition
import org.panbooru.app.theme.BookmarkIcon
import org.panbooru.app.theme.MenuIcon
import org.panbooru.app.theme.PbColors
import org.panbooru.backend.source.Tag

val SEARCH_BAR_HEIGHT = 48.dp
private val BarShape = RoundedCornerShape(24.dp)

/** The bookmark beside the search field: whether the applied search is saved, and what tapping does. */
class Bookmark(
    val saved: Boolean,
    /** `bookmarkLabel` of the saved type, or of the type a save would get. */
    val label: String,
    val onClick: () -> Unit,
    /** The menu a saved search's bookmark opens, anchored to the button. */
    val menu: @Composable () -> Unit,
)

/**
 * The floating search field with the drawer button and, once the library is open, the [bookmark].
 * Suggestions open away from the screen edge the bar sits on (upward at the bottom), best match
 * nearest the field.
 */
@Composable
fun SearchBar(
    value: TextFieldValue,
    onValueChange: (TextFieldValue) -> Unit,
    onSubmit: () -> Unit,
    suggestions: List<Tag>,
    onPick: (Tag) -> Unit,
    onOpenDrawer: () -> Unit,
    position: SearchBarPosition,
    onFocus: (Boolean) -> Unit,
    modifier: Modifier = Modifier,
    bookmark: Bookmark? = null,
) {
    Column(modifier.fillMaxWidth(), verticalArrangement = Arrangement.spacedBy(6.dp)) {
        val list = @Composable {
            if (suggestions.isNotEmpty()) Suggestions(if (position == SearchBarPosition.Bottom) suggestions.asReversed() else suggestions, onPick)
        }
        if (position == SearchBarPosition.Bottom) list()
        Row(
            Modifier
                .fillMaxWidth()
                .height(SEARCH_BAR_HEIGHT)
                .background(PbColors.glassBg.copy(alpha = 0.94f), BarShape)
                .border(1.dp, PbColors.popupBorder, BarShape),
            verticalAlignment = Alignment.CenterVertically,
        ) {
            IconButton(onClick = onOpenDrawer) { MenuIcon() }
            Box(Modifier.weight(1f), contentAlignment = Alignment.CenterStart) {
                if (value.text.isEmpty()) Text("Search Gelbooru", color = PbColors.textFaint, fontSize = 15.sp)
                BasicTextField(
                    value = value,
                    onValueChange = onValueChange,
                    singleLine = true,
                    textStyle = MaterialTheme.typography.bodyLarge.copy(color = PbColors.text),
                    cursorBrush = SolidColor(PbColors.focus),
                    keyboardOptions = KeyboardOptions(
                        capitalization = KeyboardCapitalization.None,
                        autoCorrectEnabled = false,
                        imeAction = ImeAction.Search,
                    ),
                    keyboardActions = KeyboardActions(onSearch = { onSubmit() }),
                    modifier = Modifier.fillMaxWidth().testTag("search").onFocusChanged { onFocus(it.isFocused) },
                )
            }
            if (value.text.isNotEmpty()) {
                Text(
                    "✕",
                    color = PbColors.textMuted,
                    modifier = Modifier
                        .clickable(onClickLabel = "Clear search") { onValueChange(TextFieldValue("")) }
                        .padding(horizontal = 16.dp, vertical = 12.dp),
                )
            } else if (bookmark == null) {
                Spacer(Modifier.padding(end = 8.dp))
            }
            if (bookmark != null) {
                Box {
                    IconButton(
                        onClick = bookmark.onClick,
                        modifier = Modifier
                            .testTag(if (bookmark.saved) "bookmark-filled" else "bookmark")
                            .semantics {
                                contentDescription = bookmark.label
                                stateDescription = if (bookmark.saved) "Saved" else "Not saved"
                            },
                    ) {
                        BookmarkIcon(bookmark.saved, if (bookmark.saved) PbColors.blue else PbColors.textMuted)
                    }
                    bookmark.menu()
                }
            }
        }
        if (position == SearchBarPosition.Top) list()
    }
}

@Composable
private fun Suggestions(tags: List<Tag>, onPick: (Tag) -> Unit) {
    val shape = RoundedCornerShape(16.dp)
    Column(
        Modifier
            .fillMaxWidth()
            .background(PbColors.popupBg, shape)
            .border(1.dp, PbColors.popupBorder, shape)
            .padding(vertical = 4.dp),
    ) {
        for (tag in tags) {
            Row(
                Modifier
                    .fillMaxWidth()
                    .clickable { onPick(tag) }
                    .padding(horizontal = 16.dp, vertical = 11.dp),
                verticalAlignment = Alignment.CenterVertically,
            ) {
                Text(tag.name, color = categoryColor(tag.category), modifier = Modifier.weight(1f))
                Text(tag.count.toString(), color = PbColors.textFaint)
            }
        }
    }
}

internal fun categoryColor(category: String) = when (category) {
    "artist" -> PbColors.red
    "copyright" -> androidx.compose.ui.graphics.Color(0xFFDCB0CF)
    "character" -> PbColors.green
    "metadata" -> androidx.compose.ui.graphics.Color(0xFFDBCA91)
    else -> PbColors.text
}

fun TextFieldValue.withText(text: String) = TextFieldValue(text, TextRange(text.length))
