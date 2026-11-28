#pragma once

namespace panbooru::backend
{
class Backend;
}

namespace panbooru::backend::library
{

/// Legacy `refreshSavedTags`: keeps the category of every tag on saved posts fresh in
/// `source_tags`, through `SourceService::lookupTags` (24 h cache, upstream only for stale names).
/// Fire and forget: it never delays a page reply, does nothing without Gelbooru credentials or a
/// source service, ignores failures (the last categories stay), and runs one pass at a time. The
/// refreshed categories show on the next page load. Call from the GUI thread.
void refreshSavedTags(Backend &backend);

} // namespace panbooru::backend::library
