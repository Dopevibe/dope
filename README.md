# DOPE Download Manager (DOPE Downloader)

<p align="center">
  <img src="docs/images/logo.png" alt="DOPE Download Manager logo" width="152">
</p>

<h3 align="center">A free download manager for Windows and Linux.</h3>

<p align="center">Download files, capture videos from your browser, and manage torrents in one desktop app.</p>

<p align="center"><a href="https://dope-download-manager.vercel.app"><b>dope-download-manager.vercel.app</b></a>: the official website, with downloads, step-by-step tutorials, news, and issue reporting.</p>

<p align="center">
  <a href="https://github.com/Dopevibe/dope/releases/latest"><img src="https://img.shields.io/badge/Download%20for-Windows%20(64--bit)-10B981?style=flat-square&logo=windows&logoColor=white" alt="Download for Windows (64-bit)" height="34"></a>
  <a href="#building-from-source"><img src="https://img.shields.io/badge/Build%20for-Linux-18201E?style=flat-square&logo=linux&logoColor=white" alt="Build for Linux" height="34"></a>
</p>

<p align="center">
  <b>Browser extension:</b> Chrome, Brave, Edge, Opera, Vivaldi, and Firefox (<a href="docs/browser-integration.md">setup guide</a>)<br>
  <sub>
    <img src="docs/images/browsers/chrome.png" width="16" height="16" alt="Chrome"> Chrome &nbsp;
    <img src="docs/images/browsers/brave.png" width="16" height="16" alt="Brave"> Brave &nbsp;
    <img src="docs/images/browsers/edge.png" width="16" height="16" alt="Edge"> Edge &nbsp;
    <img src="docs/images/browsers/opera.png" width="16" height="16" alt="Opera"> Opera &nbsp;
    <img src="docs/images/browsers/vivaldi.png" width="16" height="16" alt="Vivaldi"> Vivaldi &nbsp;
    <img src="docs/images/browsers/firefox.png" width="16" height="16" alt="Firefox"> Firefox
  </sub>
</p>

<p align="center">
  <a href="https://github.com/Dopevibe/dope/stargazers"><img src="https://img.shields.io/github/stars/Dopevibe/dope?style=social&label=Star%20DOPE" alt="Star DOPE on GitHub" height="28"></a><br>
  <sub><b>Like it? Give it a star.</b> DOPE has no ads and no marketing budget: stars are how people find it.</sub>
</p>

<p align="center">
  Windows 10 and 11 (64-bit) · Linux (build from source) · GNU GPL-3.0 · no ads, no trial, no sign-up
</p>

<table align="center">
  <tr>
    <td align="center" width="210"><img src="docs/images/icons/faster.png" width="76" alt="Multi-connection downloads"><br><b>Multi-Connection</b><br><sub>Split downloads into up to 32 connections for supported servers.</sub></td>
    <td align="center" width="210"><img src="docs/images/icons/free.png" width="76" alt="Free and open source"><br><b>Free &amp; Open Source</b><br><sub>Free to use, modify, and share under GNU GPL-3.0.</sub></td>
    <td align="center" width="210"><img src="docs/images/icons/video.png" width="76" alt="Browser video capture"><br><b>Browser Video Capture</b><br><sub>Catch videos from supported websites using the browser extension.</sub></td>
    <td align="center" width="210"><img src="docs/images/icons/torrent.png" width="76" alt="Built-in BitTorrent"><br><b>Built-in BitTorrent</b><br><sub>Download torrents and choose which files you want.</sub></td>
  </tr>
</table>

<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="docs/images/main-dark.png">
    <img src="docs/images/main-light.png" alt="DOPE Download Manager main window: categories, toolbar, speed graph, and download queue" width="900">
  </picture>
</p>

<p align="center">
  <a href="https://github.com/Dopevibe/dope/releases/latest"><img src="https://img.shields.io/github/v/release/Dopevibe/dope?logo=github" alt="Latest release"></a>
  <a href="https://github.com/Dopevibe/dope/releases"><img src="https://img.shields.io/github/downloads/Dopevibe/dope/total?logo=github" alt="Downloads"></a>
  <a href="https://github.com/Dopevibe/dope/actions/workflows/build-and-test.yml"><img src="https://img.shields.io/github/actions/workflow/status/Dopevibe/dope/build-and-test.yml?logo=github&label=ci" alt="CI"></a>
  <a href="https://github.com/Dopevibe/dope/stargazers"><img src="https://img.shields.io/github/stars/Dopevibe/dope?logo=github" alt="GitHub stars"></a>
  <a href="LICENSE"><img src="https://img.shields.io/github/license/Dopevibe/dope" alt="GPL-3.0 license"></a>
</p>

| [Download](#download) | [Why DOPE](#why-dope) | [Screenshots](#screenshots) | [Getting Started](docs/getting-started.md) | [Browser Setup](docs/browser-integration.md) | [Contribute](#help-make-dope-better) |
| --- | --- | --- | --- | --- | --- |

## Why DOPE?

Most download managers don't need to be complicated. DOPE brings file downloads, browser video capture, and torrents together in one place. It's built with C++20 and Qt 6, with Windows 64-bit and Linux support. It's free, open source, and made to stay that way.

- **Multi-connection HTTP/HTTPS engine (`libcurl`):** Splits supported downloads across up to 32 parallel sockets with dynamic segment stealing, NTFS sparse allocation, and crash-safe SQLite WAL resume.
- **Instant-start pre-probing:** Resolves redirects, file size, and resume capability while the confirmation window is open so sockets start right when you click **Start Download**.
- **Browser video capture:** Companion extension + Native Messaging bridge (`dope-msg-host`) for Chrome, Brave, Edge, Opera, Vivaldi, and Firefox, supporting progressive media, HLS (`.m3u8`), and DASH (`.mpd`) streams.
- **Built-in BitTorrent (`libtorrent 2.0`):** Supports `.torrent` files and `magnet:` links with selective per-file downloads, sequential playback mode, and fastresume state.
- **Per-download speed caps & completion actions:** Throttle any single transfer live, preview partial videos in VLC, verify SHA-256 hashes, or auto-sleep overnight.
- **In-app update alerts:** Silently checks GitHub Releases once every 24 hours (or anytime under **Help > Check for Updates...**).
- **Obsidian Dark & Warm Paper Light:** Switch themes instantly without pausing active downloads.

## Download

Grab the latest release from [GitHub Releases](https://github.com/Dopevibe/dope/releases/latest):

| File | Choose it when |
| --- | --- |
| **`dope-setup-win64.exe`** | **Not sure? Pick this one.** Installs DOPE on Windows 10/11 (64-bit), registers the browser bridge, and associates `.torrent` and `magnet:` links. |
| `dope-extension-chromium.zip` | You want to load the browser extension manually in Chrome, Brave, Edge, Opera, or Vivaldi ([setup steps](docs/browser-integration.md)). |
| `SHA256SUMS.txt` | You want to verify your download checksum before running the installer. |

> [!NOTE]
> Windows SmartScreen may show *"Windows protected your PC"* on early unsigned builds. Click **More info**, then **Run anyway**. Verify the file hash anytime with:
> ```powershell
> Get-FileHash .\dope-setup-win64.exe -Algorithm SHA256
> ```

> [!NOTE]
> **System requirement:** DOPE requires **64-bit Windows 10/11 (`x64`)** or Linux (built from source). 32-bit Windows is not supported.

## Screenshots

<p align="center">
  <img src="docs/images/confirm-dialog.png" alt="DOPE Download File Info dialog" width="48%">
  <img src="docs/images/progress-dialog.png" alt="DOPE Live Multi-Connection Progress dialog" width="48%">
</p>

<p align="center">
  <img src="docs/images/speed-limiter.png" alt="DOPE Per-Download Speed Limiter" width="48%">
  <img src="docs/images/add-torrent-dialog.png" alt="DOPE BitTorrent selective file picker" width="48%">
</p>

## Building from Source

**Requirements:** CMake 3.25+, Ninja, C++20 compiler (MinGW-w64 GCC on Windows or GCC/Clang on Linux), Qt 6.7+ (`Core`, `Gui`, `Widgets`, `Svg`, `Network`, plus `LinguistTools` for translations), `libcurl`, `SQLite3`, and `libtorrent-rasterbar 2.0`.

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --target dope dope-msg-host dope_tests -j 8
.\run_tests.ps1
```

All `54` automated C++ unit tests run locally offline against loopback fixtures.

## Help Make DOPE Better

DOPE is an open-source project, and contributions are welcome.

- **C++ / Qt developers:** Help improve downloads, fix bugs, and work on the desktop app.
- **WebExtension developers:** Improve browser support, video detection, and extension compatibility.
- **Linux developers:** Help with packaging (`.deb`, AppImage, Flatpak), installation, and testing across distributions.
- **Translators:** Translate DOPE into your language. See [docs/translating.md](docs/translating.md).

Found a bug or have an idea? [Open an issue](https://github.com/Dopevibe/dope/issues/new/choose) (attach logs from **Help > Open Logs Folder** if something crashed). Want to contribute code? Read [CONTRIBUTING.md](CONTRIBUTING.md), fork the repository, and send a pull request.

## Star History

If DOPE saves you time, a star is the quickest way to say so, and it helps other people discover a free download manager. [Star it on GitHub](https://github.com/Dopevibe/dope/stargazers).

<a href="https://star-history.com/#Dopevibe/dope&Date">
  <picture>
    <source media="(prefers-color-scheme: dark)" srcset="https://api.star-history.com/svg?repos=Dopevibe/dope&type=Date&theme=dark">
    <img src="https://api.star-history.com/svg?repos=Dopevibe/dope&type=Date" alt="DOPE Download Manager GitHub stars over time" width="600">
  </picture>
</a>

## Support

DOPE is free, and it will stay free. If you find it useful and want to support its development, optional sponsorship is always appreciated. All features remain available to everyone, whether they contribute or not.

Sponsorship links are maintained in [`.github/FUNDING.yml`](.github/FUNDING.yml).

## Security & License

- Report security vulnerabilities privately following [SECURITY.md](SECURITY.md).
- Copyright (c) 2026 Rashid Ali. Licensed under the [GNU General Public License v3.0](LICENSE).
- Third-party open-source credits are listed in [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md).
