# Explore package status

Done and verified against the dev server (private :3932):
- Search via POST /api/source/gelbooru/search with paging, 20 per page, multi-batch lookahead (2800 px), bottom Retry on batch failure, placeholders on a new search; results, paging, totals and applied filters stored per view in `Workspace`.
- Gallery (ListView of justified rows, squircle tiles, favorite outline, hover actions, badges, retry-once-then-icon, selection, context menu, drag payload `application/x-panbooru-posts`), SearchRow (filters, autocomplete, rating/date tokens, pending Search highlight, scroll-hide, selection bar), AlbumPicker, Favorites, QuickAlbum, `Selection` C++ singleton, search progress pill, viewer hosted by type name (real `Viewer.qml` renders, verified by screenshot).
- The Gallery `setPosts` bug is fixed (`rowsModel.posts = list`).
- `Shortcuts.triggered` handled for select-all, deselect and undo; Gallery handles keys through `Shortcuts.matches`.

Not verified interactively (no input driving): clicks, Cmd/Shift selection, album picker flows, favorite toggle, drag onto the sidebar, deep scroll anchoring, 1000+ post smoothness (memory 310 MB at about 600 posts).

Next: interactive pass, "remove" shortcut for collections (Gallery emits `removeRequested`), background-view preloading, whole-query import progress feedback.
