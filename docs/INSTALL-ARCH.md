# Installing Panbooru on Arch Linux

Panbooru is built from source. It needs Qt 6.12 or newer, which Arch's repositories already provide,
so no extra Qt installer is required. No server and no network are needed to build or test.

> These steps were written from the project's CMake files and CI setup. They have not been run on a
> real Arch install. If a package name has changed, `pacman -Ss <name>` will find the new one.

## 1. Install dependencies

```bash
sudo pacman -S --needed base-devel git cmake ninja \
    qt6-base qt6-declarative qt6-multimedia qt6-multimedia-ffmpeg qt6-svg qt6-shadertools qt6-imageformats \
    libsecret
```

What each group is for:

| Packages | Why |
| --- | --- |
| `base-devel git cmake ninja` | Compiler (C++20), build system, source checkout. CMake 3.25 or newer is needed. |
| `qt6-base` | Core, Gui, Network, Sql (with the SQLite driver) and Qt Test. |
| `qt6-declarative` | Qml, Quick and Quick Controls 2. |
| `qt6-multimedia`, `qt6-multimedia-ffmpeg` | Video and audio playback. `qt6-multimedia-gstreamer` also works as the backend. Install only one. |
| `qt6-svg`, `qt6-shadertools` | SVG icons and shader compilation. |
| `qt6-imageformats` | WebP images, which boorus serve. |
| zlib | Archive import and ZIP export. Already installed with Qt; do not install it by hand (see below). |
| `libsecret` | Provides the `secret-tool` command the app uses to keep credentials in the system keyring. |

For a Wayland session, also install `qt6-wayland`. X11 works without it.

## 2. Set up a keyring

The app stores credentials with `secret-tool`, which needs a running Secret Service provider such as
GNOME Keyring or KWallet.

```bash
sudo pacman -S --needed gnome-keyring
```

KDE users usually already have KWallet, which can provide the Secret Service. Log out and back in
after installing so the keyring starts with your session. Check that it works:

```bash
echo test | secret-tool store --label=probe service probe account probe
secret-tool lookup service probe account probe
secret-tool clear service probe account probe
```

The second command should print `test`. Without a working keyring the app cannot store credentials in
the system store. I have not checked what it does instead, so make sure the keyring works before you
enter any Gelbooru credentials.

## 3. Get the source

```bash
git clone <repository url> panbooru
cd panbooru
git checkout native
```

Panbooru lives on the `native` branch.

## 4. Build and test

Arch installs Qt system-wide, so `CMAKE_PREFIX_PATH` needs no setting. The preset reads
`QT_ROOT_DIR`, which can stay unset.

```bash
cmake --preset dev && cmake --build --preset dev && ctest --preset dev
```

For an optimized build use the `release` preset instead:

```bash
cmake --preset release && cmake --build --preset release
```

## 5. Run from the build directory

```bash
./build/dev/src/app/panbooru
```

For the release build, run `./build/release/src/app/panbooru`.

To keep your data in a different directory, set `PANBOORU_DATA_DIR`:

```bash
PANBOORU_DATA_DIR=~/panbooru-data ./build/dev/src/app/panbooru
```

### Launcher entry without the package

The package installs its own launcher entry. If you run the built binary directly, create `~/.local/share/applications/panbooru.desktop`, using your real path:

```ini
[Desktop Entry]
Type=Application
Name=Panbooru
Exec=/home/YOU/panbooru/build/release/src/app/panbooru
Icon=/home/YOU/panbooru/packaging/icon/panbooru.svg
Terminal=false
Categories=Graphics;
```

## 6. Or install as a pacman package

The repository ships a `PKGBUILD` that builds the committed `HEAD` of your local checkout, so no
public source or tarball is needed. Step 2 (the keyring) still applies; `makepkg -s` installs the
build dependencies for you.

```bash
cd packaging/arch
makepkg -si
```

This builds in Release mode, runs the tests, and installs `panbooru` and `import-legacy` into
`/usr/bin` plus a launcher entry with its icon. The package version is `0.1.0.r<commit count>.g<hash>`.
Uncommitted edits are not included, so commit first. Remove it with `sudo pacman -R panbooru`.

## 7. Import a legacy library (optional)

If you have a data directory from the old Node server, import it into a new directory. Try it on a
copy first, since the importer reads the source but is meant to be run carefully:

```bash
./build/dev/tools/import-legacy/import-legacy --from <legacy data dir> --to <new data dir> --verify-only
./build/dev/tools/import-legacy/import-legacy --from <legacy data dir> --to <new data dir> --copy
```

Then start the app with `PANBOORU_DATA_DIR=<new data dir>`.

## Troubleshooting

- **`zlib-ng-compat` and `zlib` are in conflict** — current Arch ships zlib as `zlib-ng-compat`, which
  provides `zlib`. Do not install the `zlib` package yourself and answer **no** if pacman offers to
  replace `zlib-ng-compat`. The build and the PKGBUILD only need something that provides `zlib`, and
  `zlib-ng-compat` does.

- **`Could not find a package configuration file provided by "Qt6..."`** — a Qt module is missing.
  The error names it. Map it to its Arch package, for example `Qt6ShaderTools` is `qt6-shadertools`.
- **Qt version too old** — the project requires Qt 6.12. Run `pacman -Q qt6-base` and update with
  `sudo pacman -Syu`.
- **Tests fail with a display error** — the test preset already sets `QT_QPA_PLATFORM=offscreen`. If
  you run a test binary by hand, set that variable yourself.
- **Videos do not play** — install a Multimedia backend (`qt6-multimedia-ffmpeg`) and restart the app.
- **Blank window or GPU errors** — try `QT_QUICK_BACKEND=software ./build/dev/src/app/panbooru` to
  check whether the graphics driver is at fault.
