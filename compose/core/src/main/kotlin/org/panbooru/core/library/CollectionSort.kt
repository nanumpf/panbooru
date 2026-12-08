package org.panbooru.core.library

/** Port of src/core/collectionsort.cpp. */
val COLLECTION_SORTS: List<String> = listOf("Date added", "Newest", "Oldest", "Highest score", "Random")

fun collectionSort(value: String?, fallback: String = "Date added"): String =
    if (value != null && value in COLLECTION_SORTS) value else fallback

/** The SQL `order by` expression for [sort]; [timeColumn] is used for "Date added". */
fun collectionOrder(sort: String, timeColumn: String, seed: Double = 0.0): String {
    val integer = seed.isFinite() && Math.floor(seed) == seed
    val salt = if (integer) jsNumber(seed) else "0"
    return when (sort) {
        "Newest" -> "cast(saved_items.remote_id as integer) desc, saved_items.id desc"
        "Oldest" -> "cast(saved_items.remote_id as integer) asc, saved_items.id asc"
        "Highest score" ->
            "coalesce(cast(json_extract(post_snapshots.snapshot, '$.score') as integer), -1) desc, saved_items.id desc"
        "Random" ->
            "((length(saved_items.id) * 17 + unicode(substr(saved_items.id, 1, 1)) + $salt) % 9973), saved_items.id"
        else -> "$timeColumn desc, saved_items.id desc"
    }
}
