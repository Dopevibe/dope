# Changelog

## v1.0.0 — Initial Public Release

- Native C++20 / Qt 6 Windows x64 desktop application (`dope.exe`) + Native Messaging companion (`dope-msg-host.exe`)
- Multi-connection HTTP/HTTPS engine (`libcurl` + Schannel TLS) with work-stealing segments, NTFS sparse mode, and pipelined exFAT rebuild
- Zero-reprobe instant download start and HTTP 200 first-byte abort probe
- Browser integration extension for Chrome, Brave, Edge, Opera, Vivaldi, and Firefox (`extension/`)
- Built-in BitTorrent client (`libtorrent 2.0.x`) with magnet support, file-priority trees, and sequential download mode
- In-app GitHub Releases update checker (**Help → Check for Updates...**)
- Obsidian Dark & Warm Paper Light themes
- `54/54` passing automated unit tests
