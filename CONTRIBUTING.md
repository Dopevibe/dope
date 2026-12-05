# Contributing to DOPE Download Manager

Thanks for helping improve DOPE. Anyone can submit fixes, features, browser extension improvements, Linux packages, or bug reports without needing write access to the repository.

## Ways You Can Help

- **C++ / Qt developers:** Improve the multi-connection engine, fix UI issues, and harden desktop behavior.
- **WebExtension developers:** Improve Chrome, Brave, Edge, Opera, Vivaldi, and Firefox compatibility and video detection.
- **Linux developers:** Help with `.deb`, AppImage, Flatpak packaging, installation scripts, and distro testing.
- **Everyone:** Report clear bugs with reproduction steps and logs, or test new builds.

## How Pull Requests Work

1. **Fork the repository** on GitHub to create your own copy.
2. **Clone your fork** and create a focused branch:
   ```bash
   git checkout -b fix/your-topic
   ```
3. **Make your changes** following the conventions below.
4. **Build and run tests locally** before opening a Pull Request:
   ```powershell
   .\build.ps1
   .\run_tests.ps1
   ```
5. **Push your branch to your fork** and open a **Pull Request** against `main`.
6. **Review and merge:** Automated CI builds and runs the test suite on your PR. Once checks pass and a maintainer reviews the diff, it gets merged into `main`.

## Coding Conventions

- **C++20** with Qt 6 Widgets, libcurl, libtorrent 2.0, and SQLite 3.
- Keep commits small, scoped to one fix or feature, with clear commit messages.
- Never commit personal downloads, `.db` files, credentials, or local build artifacts.
- Bug fixes in `src/direct/`, `src/torrent/`, `src/media/`, or `src/ipc/` should include a unit test in `tests/`.
- For UI changes, verify both **Obsidian** (dark) and **Warm Paper** (light) themes.

## Reporting Bugs

Open a [Bug Report](.github/ISSUE_TEMPLATE/bug.yml) or [Crash Report](.github/ISSUE_TEMPLATE/crash.yml) and include:

- Operating system (Windows 10/11 64-bit or Linux distro)
- Clear steps to reproduce
- Expected vs actual behavior
- Relevant lines from **Help > Open Logs Folder** (remove any private URLs or personal paths first)
