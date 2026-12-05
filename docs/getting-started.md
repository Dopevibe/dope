# Getting Started with DOPE Download Manager

## 1. Install on Windows (64-bit)

1. Download **`dope-setup-win64.exe`** from [GitHub Releases](https://github.com/Dopevibe/dope/releases/latest).
2. Optional checksum check in PowerShell:
   ```powershell
   Get-FileHash .\dope-setup-win64.exe -Algorithm SHA256
   ```
3. Run the installer. It installs the desktop app, registers the browser Native Messaging host, and associates `.torrent` files and `magnet:` links.

> Windows SmartScreen may show a warning on early unsigned builds. Click **More info**, then **Run anyway**.

## 2. First Download

1. Click **Add URL** on the toolbar (or copy a download link with clipboard monitoring enabled).
2. Pick your save folder or quick drive button and review the probed file size.
3. Click **Start Download**.

## 3. Useful Controls

- **Per-download speed cap:** Open the Progress window, switch to **Speed Limiter**, and pick a preset without pausing other transfers.
- **Partial video preview:** Click **Preview** in the Progress window to open what has downloaded so far in VLC or your default player.
- **Overnight actions:** Open **Options on Completion** to auto-open the finished folder, put your PC to sleep, or shut down when done.
- **Themes:** Switch anytime under **View > Theme** between Obsidian Dark and Warm Paper Light.
- **Updates:** Open **Help > Check for Updates...** anytime (DOPE also checks GitHub Releases automatically once every 24 hours).
