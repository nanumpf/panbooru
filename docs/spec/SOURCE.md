# Spec snapshot

These four documents are copied unchanged from the server repository's `plan/` directory:

- `Panbooru-Specification.md`
- `Panbooru-UI-Decisions.md` (authoritative for UI behavior)
- `Panbooru-Design-Handoff.md`
- `Panbooru-Album-Fan-Specification.md`

Source commit: `ed0f05c202de18555e87effb61b82af52d3bbf18` (snapshot taken 28 November 2026).

The `plan/*-Bundle` folders and `plan/panbooru-ui` in the server repository are frozen copies and are
not included.

## Updating

When the UI decisions change in the server repository, copy the files again, update the commit above,
and record what changed in `CHANGES.md` (create it on first update) so behavior differences between
the two clients stay deliberate.

Where the documents say "browser", read "client": browser history becomes the in-app navigation
stack, `localStorage` becomes `QSettings`, and browser-tab shortcuts become native menu actions.
