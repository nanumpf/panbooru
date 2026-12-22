# Feature mockups

Mockups are QML files rendered to PNG with the app's own `Panbooru` module: the real `Theme`,
icons, and components (`PbButton`, `IconButton`, `NavRow`, `Popover`/`PopupSurface` looks,
`SquircleMask`, `ViewerChrome`, ...). They are pictures, not working UI.

Render one (no rebuild needed; the tool is built once by `cmake --build --preset dev --target panbooru-mockup`):

```bash
./build/dev/tools/mockups/panbooru-mockup docs/features/mockups/<feature>/<name>.qml docs/features/img/<feature>-<name>.png
```

The window is invisible while it renders. Output is at the screen's pixel ratio (2x on Retina).

## Kit (`mockups/kit/`, import with `import "../kit"`)

| Type | What |
|---|---|
| `AppFrame` | 1440x900 window: `MockSidebar` + content area. `sidebar.views`, `sidebar.albums`, `sidebar.page`, `showSidebar`. Children go in the content area. |
| `MockSidebar` | Static copy of the real sidebar using the real `NavRow`. Extra children go below the view list. |
| `ExploreView` | Explore page body: `search` (a `SearchBar`) and `gallery` (a `MockGallery`). Children are overlays above both. |
| `SearchBar` | Static copy of `explore/SearchRow.qml` as it was before the December 2026 redesign. `query`, `richQuery` (StyledText for colored tags), `focused`, `dirty`, `trailing` (Component inside the field), `borderOverride`. |
| `MockGallery` | Justified rows. `tiles: [{a, hue, seed, light, favorite, selected, video, dimmed}]`; `sample(n, seed)` makes some. |
| `Tile` | One squircle thumbnail of placeholder art (`hue`, `seed`, `light`, `favorite`, `selected`, `video`, `dimmed`, `radius`). |
| `Art` | Abstract placeholder artwork (never real library content). |
| `ViewerFrame` | Immersive viewer with backdrop, image and the real `ViewerChrome`. `panelWidth` + `panel` for a right side panel; children are overlays. |

Do not edit the kit from a feature; copy a kit file into your feature folder if you need a variant.

## UI principles (from the owner)

- Simplicity without compromising functionality. Minimal, quiet chrome; no clutter, no decorative gradients.
- Consistent visual identity: only `Theme` tokens and the tag category colors
  (artist `Theme.red`, character `Theme.green`, copyright `Theme.pink`, metadata `Theme.yellow`,
  general `Theme.blue`). Popups use `Theme.popupBg`/`popupBorder`, radius `Theme.radiusPopup`;
  dialogs `Theme.dialogBg`/`dialogBorder`, `Theme.radiusDialog`; controls over the viewer use glass
  (`Theme.viewerGlass`, `Theme.glassBorder`).
- Text over pills: search tags stay plain text (like Gelbooru), at most colored.
- Short labels. Prefer "Deleted on Gelbooru" to long phrases. Sentence case.
- Prefer inline, quiet signals over modal warnings and popups.
- Font: `Theme.fontFamily`, 13 px body (`Theme.fontSize`), muted text `Theme.textMuted`/`textFaint`.
