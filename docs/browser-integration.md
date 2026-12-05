# Browser Integration

DOPE connects directly to Chrome, Brave, Edge, Opera, Vivaldi, and Firefox over Chrome/WebExtension Native Messaging (`dope-msg-host.exe`).

## Chromium Browsers (Chrome, Brave, Edge, Opera, Vivaldi)

1. Install DOPE with `dope-setup-win64.exe` (this registers the Native Messaging bridge automatically).
2. Open your browser's extensions page (`chrome://extensions`, `brave://extensions`, `edge://extensions`, `opera://extensions`, or `vivaldi://extensions`).
3. Turn on **Developer mode**.
4. Click **Load unpacked** and select the `extension` folder inside your DOPE installation directory (or unzip `dope-extension-chromium.zip` from GitHub Releases).
5. Check the bottom status bar in DOPE: **Browser Bridge** should read **Ready**.

## Firefox

1. Open `about:debugging#/runtime/this-firefox`.
2. Click **Load Temporary Add-on...** and pick `manifest.firefox.json` from the `extension` folder (signed AMO store listing is on the roadmap).

## Video Capture

When a supported progressive, HLS (`.m3u8`), or DASH (`.mpd`) video stream plays in a tab, click the DOPE toolbar icon or floating pill to pick a quality and send it straight to the desktop app with the tab's cookies and referrer intact.
