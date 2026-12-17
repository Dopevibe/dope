# Translating DOPE

DOPE uses [Qt Linguist](https://doc.qt.io/qt-6/qtlinguist-index.html) for translations. Each language lives in one file, `translations/dope_<language>.ts`. The build compiles it into DOPE automatically.

`translations/dope_en.ts` is the **template**: it lists every string the interface uses, in English. Don't translate that file. Create a file for your language as described below.

> Translation coverage is growing. The **Settings** window is ready now, and the main window and other dialogs are being prepared in follow-up changes. Re-run the update step below to pick up new strings as they arrive.

## What you need

- A DOPE build setup (see [Building from Source](../README.md#building-from-source)) with **Qt Linguist tools** installed:
  - Windows (Qt installer): included with Qt.
  - Windows (MSYS2 UCRT64): `pacman -S mingw-w64-ucrt-x86_64-qt6-tools`
  - Debian / Ubuntu: `sudo apt install qt6-tools-dev qt6-l10n-tools`
- **Qt Linguist** (the translation editor), or any editor that can open `.ts` files.

## Add a new language

1. Pick the language code. Use the Qt/ISO code, e.g. `de` (German), `fr` (French), `sr` (Serbian), or `pt_BR` (Portuguese, Brazil). Add a region only when the translation is specific to it.
2. Add your file to the `DOPE_TS_FILES` list in `CMakeLists.txt`:
   ```cmake
   set(DOPE_TS_FILES
       translations/dope_en.ts
       translations/dope_de.ts
   )
   ```
3. Generate the file with every current string in it:
   ```bash
   cmake -S . -B build -G Ninja
   cmake --build build --target update_translations
   ```
   This creates `translations/dope_de.ts`, with the language taken from the file name.
4. Open the file in Qt Linguist, translate the strings, and mark each one as finished (✓).
5. Build and run DOPE, then choose your language in **Settings → General → Language** and restart DOPE.

## Update an existing language

When strings change in the code, refresh every `.ts` file and translate whatever is new or marked unfinished:

```bash
cmake --build build --target update_translations
```

Strings that were removed from the code stay in the file, marked *vanished*, so earlier work isn't lost.

## Translation tips

- Keep placeholders like `%1` exactly as they are. You can move them within the sentence.
- Keep product and technology names untranslated: DOPE, BitTorrent, DHT, PEX, SHA-256, NTFS, exFAT, browser names.
- Keep leading spaces and trailing colons when the English has them (e.g. `  Browse...`, `Video:`). They're part of the layout.
- Check that longer translations still fit, in both the **Obsidian** (dark) and **Warm Paper** (light) themes.

## For developers: making text translatable

Only text wrapped in `tr()` (inside a `Q_OBJECT` class) or `QCoreApplication::translate("Context", "...")` reaches translators. For text the user sees, use `tr("...")` instead of `QStringLiteral("...")`. Keep `QStringLiteral` for anything that is not shown to users, such as setting keys, object names, file paths, icons and style sheets.

Language selection is handled in `src/ui/Translations.cpp` and the `ui.language` setting (`system`, `en`, or a locale code). The compiled `.qm` files are embedded under `:/i18n`, and any `dope_<code>.qm` found there is listed automatically in the Settings language selector.

## Submitting your translation

Commit your `translations/dope_<code>.ts` file and the `CMakeLists.txt` change, then open a Pull Request as described in [CONTRIBUTING.md](../CONTRIBUTING.md). A partial translation is welcome. Untranslated strings fall back to English.
