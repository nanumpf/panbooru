package org.panbooru.app.library

import androidx.compose.foundation.background
import androidx.compose.foundation.border
import androidx.compose.foundation.clickable
import androidx.compose.foundation.layout.Arrangement
import androidx.compose.foundation.layout.Box
import androidx.compose.foundation.layout.Column
import androidx.compose.foundation.layout.Row
import androidx.compose.foundation.layout.aspectRatio
import androidx.compose.foundation.layout.fillMaxSize
import androidx.compose.foundation.layout.fillMaxWidth
import androidx.compose.foundation.layout.heightIn
import androidx.compose.foundation.layout.padding
import androidx.compose.foundation.layout.safeDrawingPadding
import androidx.compose.foundation.layout.size
import androidx.compose.foundation.layout.width
import androidx.compose.foundation.lazy.grid.GridCells
import androidx.compose.foundation.lazy.grid.GridItemSpan
import androidx.compose.foundation.lazy.grid.LazyVerticalGrid
import androidx.compose.foundation.lazy.grid.items
import androidx.compose.material3.CircularProgressIndicator
import androidx.compose.material3.IconButton
import androidx.compose.material3.MaterialTheme
import androidx.compose.material3.Text
import androidx.compose.material3.TextButton
import androidx.compose.runtime.Composable
import androidx.compose.runtime.LaunchedEffect
import androidx.compose.runtime.getValue
import androidx.compose.runtime.mutableIntStateOf
import androidx.compose.runtime.mutableStateOf
import androidx.compose.runtime.remember
import androidx.compose.runtime.rememberCoroutineScope
import androidx.compose.runtime.setValue
import androidx.compose.ui.Alignment
import androidx.compose.ui.Modifier
import androidx.compose.ui.draw.clip
import androidx.compose.ui.graphics.Color
import androidx.compose.ui.layout.ContentScale
import androidx.compose.ui.platform.testTag
import androidx.compose.ui.semantics.Role
import androidx.compose.ui.semantics.contentDescription
import androidx.compose.ui.semantics.selected
import androidx.compose.ui.semantics.semantics
import androidx.compose.ui.unit.dp
import androidx.compose.ui.window.Dialog
import androidx.compose.ui.window.DialogProperties
import androidx.lifecycle.compose.collectAsStateWithLifecycle
import coil3.compose.AsyncImage
import kotlinx.coroutines.launch
import org.panbooru.app.LibraryState
import org.panbooru.app.LocalBackend
import org.panbooru.app.shell.LocalToaster
import org.panbooru.app.theme.PbColors
import org.panbooru.app.theme.SquircleShape
import org.panbooru.backend.library.Cover
import org.panbooru.backend.library.CoverFace
import org.panbooru.backend.library.Library
import org.panbooru.backend.library.LibraryResult
import org.panbooru.backend.library.READ_FAILED
import org.panbooru.backend.media.ItemMediaKey
import org.panbooru.backend.source.MediaKey
import org.panbooru.backend.source.Source
import org.panbooru.backend.source.SourceResult

/** What a [CoverEditor] edits. */
sealed interface CoverTarget {
    data class Album(val id: String) : CoverTarget

    /** A saved search; its candidates are the posts of a fresh run of its query. */
    data class Saved(val id: String) : CoverTarget
}

/** An image the cover can use: a library item, drawn by [image], found by its [tags]. */
data class CoverPick(val itemId: String, val image: Any?, val tags: List<String>)

/**
 * What the editor opens with: the four current slots (primary first) and the candidates.
 * [candidatesError] says why there are no candidates when finding them failed (offline, no API key).
 */
class CoverDraft(val slots: List<CoverPick?>, val candidates: List<CoverPick>, val candidatesError: String? = null)

/** Loads and stores one target's cover. */
interface CoverModel {
    /** The candidate search's placeholder. */
    val searchPlaceholder: String

    /** NotFound when the target is gone; any other failure says why it could not be read. */
    suspend fun load(): LibraryResult<CoverDraft>

    /** Stores the four slots (item ids, null = empty); returns an error message, or null when saved. */
    suspend fun save(slots: List<String?>): String?
}

private class AlbumCover(private val library: Library, private val id: String) : CoverModel {
    override val searchPlaceholder = "Find album images by tag…"

    override suspend fun load(): LibraryResult<CoverDraft> {
        val albums = when (val r = library.listAlbums()) {
            is LibraryResult.Ok -> r.value.albums
            is LibraryResult.Failed -> return r
        }
        val album = albums.firstOrNull { it.id == id } ?: return GONE
        val candidates = library.albumPosts(id).map { post ->
            CoverPick(post.id, ItemMediaKey(post.id, MediaKey.Variant.Preview), post.tags.map { it.name })
        }
        return LibraryResult.Ok(CoverDraft(slotsOf(album.cover, candidates), candidates))
    }

    override suspend fun save(slots: List<String?>): String? = when (val r = library.setAlbumCover(id, slots)) {
        is LibraryResult.Ok -> null
        is LibraryResult.Failed -> r.message.ifEmpty { "Cover could not be saved" }
    }
}

/**
 * A saved search's cover (SavedPage.qml's editor): the candidates are the first page of a fresh run
 * of its query through [source], the slots are post ids.
 */
private class SavedCover(private val library: Library, private val source: Source, private val id: String) : CoverModel {
    override val searchPlaceholder = "Find images by tag…"

    override suspend fun load(): LibraryResult<CoverDraft> {
        val saved = when (val r = library.getSavedSearch(id)) {
            is LibraryResult.Ok -> r.value
            is LibraryResult.Failed -> return r
        }
        val found = source.search(saved.applied.query, 0)
        val posts = (found as? SourceResult.Ok)?.value?.posts.orEmpty()
        val candidates = posts.map { CoverPick(it.id, MediaKey(it.id, MediaKey.Variant.Preview), it.tags) }
        return LibraryResult.Ok(
            CoverDraft(slotsOf(saved.cover, candidates, ::savedFaceImage), candidates, (found as? SourceResult.Failure)?.message),
        )
    }

    override suspend fun save(slots: List<String?>): String? = when (val r = library.setSavedSearchCover(id, slots)) {
        is LibraryResult.Ok -> null
        is LibraryResult.Failed -> r.message.ifEmpty { "Cover could not be saved" }
    }
}

/** What draws a saved search's cover face: its stored preview, else the post's thumbnail. */
fun savedFaceImage(face: CoverFace): Any = face.imageKey() ?: MediaKey(face.itemId, MediaKey.Variant.Preview)

/** The current faces of [cover] as picks, with the candidates' tags where the face is one of them. */
fun slotsOf(cover: Cover, candidates: List<CoverPick>, image: (CoverFace) -> Any? = { it.imageKey() }): List<CoverPick?> =
    cover.faces.map { face ->
        face?.let { f -> candidates.firstOrNull { it.itemId == f.itemId } ?: CoverPick(f.itemId, image(f), emptyList()) }
    }

/** The [CoverModel] for [target]; a saved search's candidates come from [source]. */
fun coverModel(library: Library, target: CoverTarget, source: Source): CoverModel = when (target) {
    is CoverTarget.Album -> AlbumCover(library, target.id)
    is CoverTarget.Saved -> SavedCover(library, source, target.id)
}

private const val SLOTS = 4

private val GONE = LibraryResult.Failed(LibraryResult.Failed.Code.NotFound, "")

/**
 * The cover editor (CoverEditor.qml) as a full-screen sheet: the primary slot large on top, the
 * three supporting slots below it, then the candidates, searchable by tag. Tap a candidate to put
 * it in the chosen slot (or the first free one); tap a slot to choose it. Nothing is stored until
 * Save. [onDone] runs after a save or Cancel, or when the target is gone or could not be read (a
 * toast says which, unless it is simply gone). A saved search's
 * candidates are a fresh run of its query through [source].
 */
@Composable
fun CoverEditor(target: CoverTarget, onDone: () -> Unit, cover: CoverModel? = null, source: Source = LocalBackend.current.gelbooru) {
    val state by LocalBackend.current.libraryState.collectAsStateWithLifecycle()
    val library = (state as? LibraryState.Ready)?.library
    val model = remember(target, cover, library, source) { cover ?: library?.let { coverModel(it, target, source) } }
    Dialog(
        onDismissRequest = onDone,
        properties = DialogProperties(usePlatformDefaultWidth = false, decorFitsSystemWindows = false, dismissOnClickOutside = false),
    ) {
        Box(Modifier.fillMaxSize().background(PbColors.dialogBg).safeDrawingPadding()) {
            if (model == null) {
                // No library.
                Column {
                    IconButton(onClick = onDone, modifier = Modifier.semantics { contentDescription = "Cancel" }) {
                        Text("✕", color = PbColors.textMuted)
                    }
                    Text(
                        "Library could not be opened",
                        color = PbColors.red,
                        modifier = Modifier.padding(24.dp),
                    )
                }
            } else {
                EditorContent(model, onDone)
            }
        }
    }
}

@Composable
private fun EditorContent(model: CoverModel, onDone: () -> Unit) {
    val scope = rememberCoroutineScope()
    var draft by remember { mutableStateOf<List<CoverPick?>>(List(SLOTS) { null }) }
    var candidates by remember { mutableStateOf<List<CoverPick>?>(null) }
    var candidatesError by remember { mutableStateOf<String?>(null) }
    var chosen by remember { mutableIntStateOf(-1) }
    var query by remember { mutableStateOf("") }
    var saving by remember { mutableStateOf(false) }
    var error by remember { mutableStateOf("") }

    val toaster = LocalToaster.current
    LaunchedEffect(model) {
        val loaded = when (val r = model.load()) {
            is LibraryResult.Ok -> r.value
            is LibraryResult.Failed -> {
                if (r.code != LibraryResult.Failed.Code.NotFound) toaster.show(r.message.ifEmpty { READ_FAILED })
                onDone()
                return@LaunchedEffect
            }
        }
        draft = loaded.slots + List(SLOTS - loaded.slots.size) { null }
        candidates = loaded.candidates
        candidatesError = loaded.candidatesError
    }

    val ids = draft.mapNotNull { it?.itemId }
    val canSave = !saving && ids.isNotEmpty() && ids.size == ids.toSet().size

    fun place(pick: CoverPick) {
        val next = draft.toMutableList()
        val at = next.indexOfFirst { it?.itemId == pick.itemId }
        val to = when {
            chosen >= 0 -> chosen
            at >= 0 -> return
            else -> next.indexOfFirst { it == null }.takeIf { it >= 0 } ?: SLOTS - 1
        }
        // Already in another slot: the two swap.
        if (at >= 0) next[at] = next[to]
        next[to] = pick
        draft = next
        chosen = -1
    }

    Column(Modifier.fillMaxSize()) {
        Row(Modifier.fillMaxWidth().padding(horizontal = 4.dp), verticalAlignment = Alignment.CenterVertically) {
            IconButton(onClick = onDone, modifier = Modifier.semantics { contentDescription = "Cancel" }) {
                Text("✕", color = PbColors.textMuted)
            }
            Text("Edit cover", style = MaterialTheme.typography.titleMedium, modifier = Modifier.weight(1f))
            TextButton(
                enabled = canSave,
                onClick = {
                    saving = true
                    error = ""
                    scope.launch {
                        val failed = model.save(draft.map { it?.itemId })
                        saving = false
                        if (failed == null) onDone() else error = failed
                    }
                },
                modifier = Modifier.heightIn(min = 48.dp),
            ) { Text(if (saving) "Saving…" else "Save") }
        }
        val all = candidates
        val needle = query.trim().lowercase()
        val visible = when {
            all == null -> emptyList()
            needle.isEmpty() -> all
            else -> all.filter { c -> c.tags.any { needle in it.lowercase() } }
        }
        // One scrolling grid: the slots and the search scroll away above the candidates.
        LazyVerticalGrid(
            columns = GridCells.Adaptive(96.dp),
            modifier = Modifier.weight(1f).padding(horizontal = 12.dp),
            horizontalArrangement = Arrangement.spacedBy(6.dp),
            verticalArrangement = Arrangement.spacedBy(6.dp),
        ) {
            item(key = "slots", span = { GridItemSpan(maxLineSpan) }) {
                Column(Modifier.fillMaxWidth().padding(horizontal = 4.dp), horizontalAlignment = Alignment.CenterHorizontally) {
                    Slot(draft[0], 0, chosen == 0, "Primary cover", Modifier.width(150.dp)) { chosen = if (chosen == 0) -1 else 0 }
                    Row(Modifier.padding(top = 12.dp), horizontalArrangement = Arrangement.spacedBy(12.dp)) {
                        for (i in 1 until SLOTS) {
                            val label = if (draft[i] != null) "Supporting image $i" else "Empty supporting image $i"
                            Slot(draft[i], i, chosen == i, label, Modifier.width(76.dp)) { chosen = if (chosen == i) -1 else i }
                        }
                    }
                    if (chosen >= 0 && draft[chosen] != null) {
                        TextButton(onClick = {
                            draft = draft.toMutableList().also { it[chosen] = null }
                            chosen = -1
                        }, modifier = Modifier.heightIn(min = 48.dp)) { Text("Remove from cover") }
                    }
                    if (error.isNotEmpty()) Text(error, color = PbColors.red, modifier = Modifier.padding(top = 8.dp))
                    PickerField(
                        query,
                        { query = it },
                        model.searchPlaceholder,
                        Modifier
                            .fillMaxWidth()
                            .padding(vertical = 12.dp)
                            .testTag("cover-search")
                            .semantics { contentDescription = "Find cover images by tag" },
                    )
                    when {
                        all == null -> CircularProgressIndicator(Modifier.padding(24.dp).size(28.dp), color = PbColors.textMuted, strokeWidth = 2.5.dp)
                        all.isEmpty() && candidatesError != null -> Text(
                            candidatesError.orEmpty(),
                            color = PbColors.red,
                            modifier = Modifier.padding(24.dp).testTag("cover-candidates-error"),
                        )
                        visible.isEmpty() -> Text(
                            if (all.isEmpty()) "No images to choose from yet." else "No matching images.",
                            color = PbColors.textFaint,
                            modifier = Modifier.padding(24.dp),
                        )
                    }
                }
            }
            items(visible, key = { it.itemId }) { pick ->
                val used = draft.any { it?.itemId == pick.itemId }
                Thumb(
                    pick,
                    Modifier
                        .aspectRatio(1f)
                        .then(if (used) Modifier.border(2.dp, PbColors.accent, CandidateShape) else Modifier)
                        .clickable(role = Role.Button, onClickLabel = "Use as cover") { place(pick) }
                        .testTag("cover-candidate-${pick.itemId}")
                        .semantics { contentDescription = labelFor(pick) },
                )
            }
        }
    }
}

private val CandidateShape = SquircleShape(10.dp)
private val SlotShape = SquircleShape(12.dp)

private fun labelFor(pick: CoverPick): String = pick.tags.take(3).joinToString(", ").ifEmpty { "Cover image" }

@Composable
private fun Slot(pick: CoverPick?, index: Int, chosen: Boolean, label: String, modifier: Modifier, onClick: () -> Unit) {
    Box(
        modifier
            .aspectRatio(SLOT_ASPECT)
            .clip(SlotShape)
            .background(Color(0xFF10141D))
            .border(if (chosen) 2.dp else 1.dp, if (chosen) PbColors.focus else PbColors.fieldBorder, SlotShape)
            .clickable(role = Role.Button, onClick = onClick)
            .testTag("cover-slot-$index")
            .semantics {
                contentDescription = label
                selected = chosen
            },
    ) {
        if (pick != null) Thumb(pick, Modifier.fillMaxSize())
    }
}

/** CoverEditor.qml's primary slot: 170 x 185. */
private const val SLOT_ASPECT = 170f / 185f

@Composable
private fun Thumb(pick: CoverPick, modifier: Modifier) {
    Box(modifier.clip(CandidateShape).background(PbColors.tileBg)) {
        if (pick.image != null) {
            AsyncImage(
                model = pick.image,
                contentDescription = null,
                imageLoader = LocalBackend.current.imageLoader,
                contentScale = ContentScale.Crop,
                modifier = Modifier.fillMaxSize(),
            )
        }
    }
}
