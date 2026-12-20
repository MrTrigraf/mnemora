<p align="left">
  <kbd><b>English</b></kbd>
  <a href="README.md"><kbd>Русский</kbd></a>
</p>

# Mnemora

[![Tests](https://github.com/MrTrigraf/mnemora/actions/workflows/test.yml/badge.svg)](https://github.com/MrTrigraf/mnemora/actions/workflows/test.yml)
![Version](https://img.shields.io/badge/version-1.2.0-FFD60A?style=flat-square)
![Qt](https://img.shields.io/badge/Qt-6-41CD52?style=flat-square&logo=qt&logoColor=white)
![Wayland](https://img.shields.io/badge/Linux-Wayland-1793D1?style=flat-square&logo=linux&logoColor=white)
![License](https://img.shields.io/badge/license-MIT-blue?style=flat-square)

A local editor for Markdown notes, code, and configs. Plain files on disk, with no cloud, accounts, or plugins. Plain-style UI built with Qt 6 Quick/QML: one active file and minimal settings.

## Contents

- [Features](#features)
- [Screenshots](#screenshots)
- [Performance and Obsidian comparison](#performance-and-obsidian-comparison)
- [Installation](#installation)
- [Usage](#usage)
- [Keyboard shortcuts](#keyboard-shortcuts)
- [Settings and themes](#settings-and-themes)
- [Development](#development)
- [License](#license)

## Features

- **Markdown Live Preview.** GFM tables, callouts, frontmatter, checkboxes, syntax-highlighted code blocks, wikilinks, embeds, tags, backlinks, and line wrapping. The active block is edited as source.
- **Images.** PNG, JPEG, WebP, GIF, BMP, SVG, TIFF, TGA, and ICO in Live Preview: wikilinks, Markdown links, data URIs, sizes `|W` / `|WxH` and `"=WxH"`, HTML alignment (`align`, `text-align`, `<center>`), paste and drag-and-drop. An image selected in the tree opens in the built-in viewer in the right pane: wheel zoom, drag pan, double-click reset, close with `Esc` or `Ctrl+W`.
- **Vaults without migration.** Any folder opens as a vault: lazy tree, quick open with `Ctrl+O`, full-text search, templates, icons, file operations, images, and trash.
- **Code and config editing.** 37 languages, common encodings, BOM and line-ending preservation, atomic writes, external change detection, undo/redo, IME, and zoom.
- **Git.** Diff, stage/unstage, commit, pull, push, conflict handling, and askpass in a dedicated window.
- **Large files.** Only the visible area is laid out; above 10 MiB highlighting and Live Preview are disabled, and highlighting can be enabled manually.
- **Configuration.** External `theme.json` with hot reload, UI zoom, line numbers, and the default Markdown mode.

## Screenshots

![Mnemora — Markdown Live Preview](docs/screenshots/live-preview.png)

| Main menu | Quick open |
| :---: | :---: |
| ![Mnemora main menu](docs/screenshots/main-menu.png) | ![Quick open for vault files](docs/screenshots/quick-open.png) |

## Performance and Obsidian comparison

Measured on 2026-12-20: Mnemora 1.2.0 (optimized working build) and Obsidian
1.15.1 on a copy of the same real vault (155 MB, 498 files, 209 Markdown notes,
5 community plugins; largest note 188,720 bytes; the `screenshots/` directory was
excluded for comparability with the 1.0.0 measurements). Configuration and cache
profiles were isolated, results are the median of two runs, memory is the PSS/RSS
sum across the process tree, the OS page cache was not dropped, and the
performance power profile was used. Mnemora startup is time to window appearance;
Obsidian startup is time to note title readiness, with the window appearing earlier.

| Metric | Mnemora, note | Mnemora, vault | Obsidian, vault + note |
|---|---:|---:|---:|
| Cold start | 268 ms | 235 ms | 765 ms; window after 473 ms |
| Warm start | 285 ms | 228 ms | 808 ms; window after 452 ms |
| Peak PSS, cold / warm | 106 / 104 MiB | 100 / 97 MiB | 435 / 420 MiB |
| Peak RSS, cold / warm | 181 / 178 MiB | 175 / 171 MiB | 795 / 779 MiB |
| CPU over 8 s | 0.73 / 0.81 s | 0.34 / 0.32 s | 3.29 / 2.71 s |
| Processes | 1 | 1 | 6 |

| | Mnemora | Obsidian |
|---|---:|---:|
| Installed application size | 4.80 MiB | 23.81 MiB + Electron 337.98 MiB = 361.79 MiB |
| Compressed packages | 1.72 MiB | 6.26 + 95.98 = 102.24 MiB |
| User data | config 0.4 KiB, cache 0.95 MiB, no vault metadata | `~/.config/obsidian` 42.8 MiB; vault `.obsidian` 9.7 MiB, of which Excalidraw about 8 MiB |
| Direct dependencies | 4 (+ 2 optional) | 5, including `electron43` |
| Full Arch dependency tree | 144 packages / 832.50 MiB; 837.30 MiB including the app | 189 packages / 1136.66 MiB; 1160.47 MiB including the app |
| Actually installed in the transaction on this system | 1 package, dependencies already present | 2 packages: `obsidian` and `electron43` |

Note: Obsidian loaded 5 plugins during the test; Mnemora has no plugins. The
full dependency tree includes Arch base libraries already installed.

## Installation

### Arch Linux

Download `mnemora-x86_64.pkg.tar.zst` and `SHA256SUMS` from [GitHub Releases](https://github.com/MrTrigraf/mnemora/releases/latest), verify them, and install the package:

```sh
sha256sum -c SHA256SUMS
sudo pacman -U mnemora-x86_64.pkg.tar.zst
```

### Clone

```sh
git clone https://github.com/MrTrigraf/mnemora.git
# or over SSH
git clone git@github.com:MrTrigraf/mnemora.git
```

### Build package

```sh
cd mnemora/packaging
makepkg -si
```

### From source

```sh
cd mnemora
./bin/build
sudo make -C build install
```

Building requires `qmake6`, `g++`, `make`, and Qt 6 Core, Gui, Qml, Quick, QuickControls2, Network, and Test modules. Installation places the application, desktop file, icon, README, and licenses under `/usr`.

## Usage

```sh
mnemora            # main menu
mnemora ~/Notes    # open a folder as a vault
mnemora file.md    # open a single file
mnemora --help
```

A file opens in the single-file editor, and a folder opens as a vault. Without arguments, the main menu is shown with recent folders.

## Keyboard shortcuts

| Keys | Action |
| --- | --- |
| `Ctrl+O` | Quick open vault files or open a file |
| `Ctrl+W` | Close file or image viewer |
| `Ctrl+Shift+F` | Full-text vault search |
| `Ctrl+F` / `Ctrl+H` | Find / find and replace |
| `Ctrl+E` | Markdown Live Preview / source |
| `Ctrl+S` | Save file |
| `Ctrl+B` | Show or hide the sidebar |
| `Ctrl+Shift+H` | Main menu |
| `Ctrl+N` / `Ctrl+Shift+N` | New file / new folder |
| `Ctrl+Shift+M` | Insert template |
| `Ctrl+Shift+I` | Insert image link |
| `Esc` | Close viewer, dialog, or focus files |
| `Ctrl+,` | Settings |
| `F1` | All keyboard shortcuts |

## Settings and themes

Configuration lives in `~/.config/mnemora/`; the `MNEMORA_CONFIG_DIR` environment variable overrides the directory.

- `settings.json` — recent folders, window geometry, sidebar width, zoom, line numbers, and the Live Preview default.
- `theme.json` — optional theme, including through a symlink. Schema version 1 is supported, partial palettes are completed automatically, and changes apply without restarting.

## Development

```sh
./bin/build   # build
./bin/test    # 81 Qt tests and smoke checks
./bin/bench   # 1, 10, 50, and 100 MiB benchmark
```

Stack: C++17, Qt 6 Quick/QML, qmake6, and make; CMake is not used. The package and release are built in GitHub Actions.

## License

Released under the [MIT](LICENSE) license. Third-party components and their licenses are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
