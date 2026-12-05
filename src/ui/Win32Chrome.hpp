#pragma once

#include <QWidget>
#include <QPixmap>
#include <QImage>
#include <QPainter>
#include <QFileInfo>
#include <QString>

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#endif

namespace dope::ui {

inline void ApplyNativeTitleBarTheme(QWidget* widget, bool dark) {
#ifdef _WIN32
    if (!widget) return;
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd) return;

    BOOL useDark = dark ? TRUE : FALSE;
    constexpr DWORD kDwmwaDarkMode = 20;
    constexpr DWORD kDwmwaDarkModeLegacy = 19;
    if (FAILED(DwmSetWindowAttribute(hwnd, kDwmwaDarkMode, &useDark, sizeof(useDark)))) {
        DwmSetWindowAttribute(hwnd, kDwmwaDarkModeLegacy, &useDark, sizeof(useDark));
    }

    constexpr DWORD kDwmwaBorderColor = 34;
    constexpr DWORD kDwmwaCaptionColor = 35;
    COLORREF captionColor = dark ? RGB(17, 19, 22) : RGB(244, 242, 237);
    COLORREF borderColor = dark ? RGB(38, 44, 52) : RGB(214, 208, 196);
    DwmSetWindowAttribute(hwnd, kDwmwaCaptionColor, &captionColor, sizeof(captionColor));
    DwmSetWindowAttribute(hwnd, kDwmwaBorderColor, &borderColor, sizeof(borderColor));
#else
    (void)widget;
    (void)dark;
#endif
}

// Reliably brings an IPC-triggered dialog above browsers (Brave/Chrome/Edge) on Windows 10/11
inline void ForceBringWindowToFront(QWidget* widget) {
    if (!widget) return;
    widget->setWindowState((widget->windowState() & ~Qt::WindowMinimized) | Qt::WindowActive);
    widget->show();
    widget->raise();
    widget->activateWindow();
#ifdef _WIN32
    HWND hwnd = reinterpret_cast<HWND>(widget->winId());
    if (!hwnd) return;

    HWND fgWnd = GetForegroundWindow();
    DWORD curTid = GetCurrentThreadId();
    DWORD fgTid = fgWnd ? GetWindowThreadProcessId(fgWnd, nullptr) : 0;

    bool attached = false;
    if (fgTid != 0 && fgTid != curTid) {
        attached = (AttachThreadInput(fgTid, curTid, TRUE) != 0);
    }

    ShowWindow(hwnd, IsIconic(hwnd) ? SW_RESTORE : SW_SHOW);
    // Brief TOPMOST -> NOTOPMOST z-order pulse guarantees surface visibility without locking permanently on top
    SetWindowPos(hwnd, HWND_TOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    SetWindowPos(hwnd, HWND_NOTOPMOST, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_SHOWWINDOW);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);

    if (attached) {
        AttachThreadInput(fgTid, curTid, FALSE);
    }
#endif
}

// Queries Windows shell associated application/file-type icon (e.g., VLC cone for .mp4, 7-Zip for .7z)
inline QPixmap GetWindowsFileTypeIcon(const QString& fileNameOrExt, int targetSize = 40) {
#ifdef _WIN32
    QString probe = fileNameOrExt.trimmed();
    if (probe.isEmpty()) {
        probe = QStringLiteral("file.bin");
    } else if (!probe.contains('.')) {
        probe = QStringLiteral("file.") + probe;
    } else {
        QFileInfo fi(probe);
        if (!fi.suffix().isEmpty()) {
            probe = QStringLiteral("file.") + fi.suffix();
        }
    }

    std::wstring probeW = probe.toStdWString();
    SHFILEINFOW sfi{};
    UINT flags = SHGFI_ICON | SHGFI_LARGEICON | SHGFI_USEFILEATTRIBUTES;
    if (SHGetFileInfoW(probeW.c_str(), FILE_ATTRIBUTE_NORMAL, &sfi, sizeof(sfi), flags) && sfi.hIcon) {
        QImage img = QImage::fromHICON(sfi.hIcon);
        DestroyIcon(sfi.hIcon);
        if (!img.isNull()) {
            return QPixmap::fromImage(img).scaled(targetSize, targetSize, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
    }
#else
    (void)fileNameOrExt;
    (void)targetSize;
#endif
    return QPixmap();
}

// Draws a refined matte obsidian artwork backdrop scaled with cover semantics + legibility scrim
inline void PaintObsidianBackdrop(QPainter& p, const QRect& rect, const QPixmap& bg, double imageAlpha = 0.42) {
    p.fillRect(rect, QColor(14, 17, 22));
    if (bg.isNull() || rect.width() <= 0 || rect.height() <= 0) return;

    QPixmap scaled = bg.scaled(rect.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
    int sx = std::max(0, (scaled.width() - rect.width()) / 2);
    int sy = std::max(0, (scaled.height() - rect.height()) / 2);

    p.save();
    p.setOpacity(imageAlpha);
    p.drawPixmap(rect, scaled, QRect(sx, sy, rect.width(), rect.height()));
    p.restore();

    // Subtle matte contrast scrim so crisp white typography always pops effortlessly
    QLinearGradient scrim(rect.topLeft(), rect.bottomLeft());
    scrim.setColorAt(0.0, QColor(12, 15, 20, 90));
    scrim.setColorAt(0.5, QColor(14, 17, 22, 145));
    scrim.setColorAt(1.0, QColor(14, 17, 22, 205));
    p.fillRect(rect, scrim);
}

} // namespace dope::ui
