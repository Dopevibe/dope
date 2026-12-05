#pragma once

#include "common/Types.hpp"
#include <QIcon>
#include <QPainter>
#include <QPen>
#include <QPixmap>
#include <QSvgRenderer>
#include <QByteArray>
#include <QString>
#include <algorithm>

namespace dope::ui {

class IconProvider {
public:
    static inline bool s_darkMode = true;

    static void SetDarkMode(bool dark) { s_darkMode = dark; }
    static bool IsDarkMode() { return s_darkMode; }

    static QIcon MakeThemedStudioIcon(const QString& iconFileName,
                                      const QString& fallbackSvgInner = QString(),
                                      const QString& fallbackColor = QStringLiteral("#E7E6E1"),
                                      int size = 20) {
        QString themedPath = s_darkMode
            ? (QStringLiteral(":/icons/studio/") + iconFileName)
            : (QStringLiteral(":/icons/studio_light/") + iconFileName);
        QPixmap pm(themedPath);
        if (pm.isNull()) {
            pm.load(QStringLiteral(":/icons/studio/") + iconFileName);
        }
        if (!pm.isNull()) {
            QIcon ic;
            ic.addPixmap(pm.scaled(16, 16, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            ic.addPixmap(pm.scaled(20, 20, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            ic.addPixmap(pm.scaled(24, 24, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            ic.addPixmap(pm.scaled(32, 32, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            ic.addPixmap(pm.scaled(48, 48, Qt::KeepAspectRatio, Qt::SmoothTransformation));
            return ic;
        }
        if (!fallbackSvgInner.isEmpty()) {
            return MakeSvgIcon(fallbackSvgInner, fallbackColor, size);
        }
        return QIcon();
    }

    static QIcon MakeSvgIcon(const QString& svgInner, const QString& colorHex = QStringLiteral("#E7E6E1"), int size = 20) {
        QString fullSvg = QStringLiteral(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 24 24\" width=\"%1\" height=\"%1\" "
            "fill=\"none\" stroke=\"%2\" stroke-width=\"1.9\" stroke-linecap=\"round\" stroke-linejoin=\"round\">%3</svg>")
            .arg(size).arg(colorHex, svgInner);
        QSvgRenderer renderer(fullSvg.toUtf8());
        QPixmap pm(size, size);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        renderer.render(&p);
        return QIcon(pm);
    }

    static QIcon AppLogo() {
        QIcon ic(QStringLiteral(":/logo.png"));
        if (!ic.isNull()) return ic;
        return QIcon(QStringLiteral(":/dope.ico"));
    }

    // Live system-tray icon for active/minimized downloads: ChatGPT obsidian+emerald ring with live progress arc
    static QIcon ActiveTrayIconWithProgress(int pct) {
        pct = std::clamp(pct, 0, 100);
        QPixmap base(QStringLiteral(":/icons/tray_active_dl.png"));
        if (base.isNull()) return QIcon(QStringLiteral(":/icons/tray_active.png"));

        auto renderSize = [&](int sz) -> QPixmap {
            QPixmap canvas(sz, sz);
            canvas.fill(Qt::transparent);
            QPainter p(&canvas);
            p.setRenderHint(QPainter::Antialiasing);
            p.setRenderHint(QPainter::SmoothPixmapTransform);

            // Base ChatGPT icon scaled slightly inset so crisp live progress arc fits cleanly on outer rim
            int inset = std::max(1, sz / 12);
            QRect inner(inset, inset, sz - 2 * inset, sz - 2 * inset);
            p.drawPixmap(inner, base.scaled(inner.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation));

            // Crisp outer live progress track + active emerald sweep arc
            qreal stroke = std::max<qreal>(2.2, sz * 0.11);
            QRectF ringRect(stroke / 2.0 + 0.5, stroke / 2.0 + 0.5, sz - stroke - 1.0, sz - stroke - 1.0);
            QPen trackPen(QColor(15, 23, 32, 165), stroke, Qt::SolidLine, Qt::RoundCap);
            p.setPen(trackPen);
            p.drawEllipse(ringRect);

            if (pct > 0) {
                QPen arcPen(QColor(52, 211, 153), stroke, Qt::SolidLine, Qt::RoundCap);
                p.setPen(arcPen);
                int span = -static_cast<int>((pct / 100.0) * 360.0 * 16.0);
                p.drawArc(ringRect, 90 * 16, span);
            }
            return canvas;
        };

        QIcon ic;
        ic.addPixmap(renderSize(16));
        ic.addPixmap(renderSize(24));
        ic.addPixmap(renderSize(32));
        ic.addPixmap(renderSize(48));
        ic.addPixmap(renderSize(64));
        return ic;
    }

    // Toolbar Studio Icons (auto-switches between Dark Obsidian set & High-Contrast Light set)
    static QIcon AddUrl()     { return MakeThemedStudioIcon(QStringLiteral("add_url.png"), QStringLiteral("<path d=\"M12 5v14M5 12h14\"/>"), QStringLiteral("#FFFFFF")); }
    static QIcon AddTorrent() { return MakeThemedStudioIcon(QStringLiteral("torrent.png"), QStringLiteral("<circle cx=\"12\" cy=\"5\" r=\"2.5\"/><circle cx=\"6\" cy=\"17\" r=\"2.5\"/><circle cx=\"18\" cy=\"17\" r=\"2.5\"/>"), QStringLiteral("#34D399")); }
    static QIcon Start()      { return MakeThemedStudioIcon(QStringLiteral("start.png"), QStringLiteral("<polygon points=\"6 4 20 12 6 20 6 4\" fill=\"#34D399\" stroke=\"#34D399\"/>")); }
    static QIcon Pause()      { return MakeThemedStudioIcon(QStringLiteral("pause.png"), QStringLiteral("<rect x=\"6\" y=\"4\" width=\"4\" height=\"16\" rx=\"1\"/><rect x=\"14\" y=\"4\" width=\"4\" height=\"16\" rx=\"1\"/>"), QStringLiteral("#FBBF24")); }
    static QIcon Stop()       { return MakeThemedStudioIcon(QStringLiteral("stop.png"), QStringLiteral("<rect x=\"5\" y=\"5\" width=\"14\" height=\"14\" rx=\"2\"/>"), QStringLiteral("#9CA3AF")); }
    static QIcon Remove()     { return MakeThemedStudioIcon(QStringLiteral("remove.png"), QStringLiteral("<polyline points=\"3 6 5 6 21 6\"/><path d=\"M19 6l-1 14a2 2 0 0 1-2 2H8a2 2 0 0 1-2-2L5 6\"/>"), QStringLiteral("#FDA4AF")); }
    static QIcon SpeedLimit() { return MakeThemedStudioIcon(QStringLiteral("speed.png"), QStringLiteral("<path d=\"M12 14l4-4\"/><path d=\"M3.34 19a10 10 0 1 1 17.32 0\"/>"), QStringLiteral("#60A5FA")); }
    static QIcon Settings()   { return MakeThemedStudioIcon(QStringLiteral("settings.png"), QStringLiteral("<circle cx=\"12\" cy=\"12\" r=\"3\"/>"), QStringLiteral("#C7CBD3")); }
    static QIcon Folder()     { return MakeThemedStudioIcon(QStringLiteral("open_folder.png"), QStringLiteral("<path d=\"M22 19a2 2 0 0 1-2 2H4a2 2 0 0 1-2-2V5a2 2 0 0 1 2-2h5l2 3h9a2 2 0 0 1 2 2z\"/>"), QStringLiteral("#F59E0B")); }
    static QIcon AboutInfo()  { return MakeThemedStudioIcon(QStringLiteral("info.png"), QStringLiteral("<circle cx=\"12\" cy=\"12\" r=\"9\"/><line x1=\"12\" y1=\"16\" x2=\"12\" y2=\"12\"/><line x1=\"12\" y1=\"8\" x2=\"12.01\" y2=\"8\"/>"), QStringLiteral("#60A5FA")); }
    static QIcon Refresh()    { return MakeThemedStudioIcon(QStringLiteral("refresh.png"), QStringLiteral("<polyline points=\"23 4 23 10 17 10\"/><path d=\"M20.49 15a9 9 0 1 1-2.12-9.36L23 10\"/>"), QStringLiteral("#34D399")); }
    static QIcon Shield()     { return MakeThemedStudioIcon(QStringLiteral("completed.png"), QStringLiteral("<path d=\"M12 22s8-4 8-10V5l-8-3-8 3v7c0 6 8 10 8 10z\"/><polyline points=\"9 12 11 14 15 10\"/>"), QStringLiteral("#34D399")); }

    // Sidebar Studio Icons
    static QIcon SidebarAll()         { return MakeThemedStudioIcon(QStringLiteral("all_downloads.png")); }
    static QIcon SidebarDownloading() { return MakeThemedStudioIcon(QStringLiteral("downloading.png")); }
    static QIcon SidebarQueued()      { return MakeThemedStudioIcon(QStringLiteral("queued.png")); }
    static QIcon SidebarCompleted()   { return MakeThemedStudioIcon(QStringLiteral("completed.png")); }
    static QIcon SidebarPaused()      { return MakeThemedStudioIcon(QStringLiteral("paused_amber.png")); }
    static QIcon SidebarFailed()      { return MakeThemedStudioIcon(QStringLiteral("failed.png")); }
    static QIcon SidebarSeeding()     { return MakeThemedStudioIcon(QStringLiteral("seeding.png")); }
    static QIcon SidebarVideo()       { return MakeThemedStudioIcon(QStringLiteral("file_video.png")); }
    static QIcon SidebarArchive()     { return MakeThemedStudioIcon(QStringLiteral("file_archive.png")); }
    static QIcon SidebarProgram()     { return MakeThemedStudioIcon(QStringLiteral("file_program.png")); }
    static QIcon SidebarAudio()       { return MakeThemedStudioIcon(QStringLiteral("file_audio.png")); }
    static QIcon SidebarDocs()        { return MakeThemedStudioIcon(QStringLiteral("file_doc.png")); }
    static QIcon SidebarTorrentFile() { return MakeThemedStudioIcon(QStringLiteral("file_torrent.png")); }
    static QIcon SidebarGenericFile() { return MakeThemedStudioIcon(QStringLiteral("file_generic.png")); }
    static QIcon SidebarScheduler()   { return MakeThemedStudioIcon(QStringLiteral("queued.png")); }

    static QIcon FileIconForName(const QString& fileName, Protocol proto) {
        if (proto == Protocol::BitTorrent) {
            return SidebarTorrentFile();
        }
        QString low = fileName.toLower();
        if (low.endsWith(".mp4") || low.endsWith(".mkv") || low.endsWith(".webm") || low.endsWith(".mov") || low.endsWith(".avi") || low.endsWith(".ts")) {
            return SidebarVideo();
        }
        if (low.endsWith(".pkg") || low.endsWith(".zip") || low.endsWith(".7z") || low.endsWith(".rar") || low.endsWith(".iso") || low.endsWith(".tar.gz") || low.endsWith(".gz")) {
            return SidebarArchive();
        }
        if (low.endsWith(".mp3") || low.endsWith(".m4a") || low.endsWith(".flac") || low.endsWith(".ogg") || low.endsWith(".wav") || low.endsWith(".opus")) {
            return SidebarAudio();
        }
        if (low.endsWith(".exe") || low.endsWith(".msi") || low.endsWith(".apk") || low.endsWith(".apks") || low.endsWith(".dmg") || low.endsWith(".deb") || low.endsWith(".AppImage")) {
            return SidebarProgram();
        }
        if (low.endsWith(".pdf") || low.endsWith(".doc") || low.endsWith(".docx") || low.endsWith(".txt") || low.endsWith(".md") || low.endsWith(".csv") || low.endsWith(".xlsx")) {
            return SidebarDocs();
        }
        if (low.endsWith(".torrent")) {
            return SidebarTorrentFile();
        }
        return SidebarGenericFile();
    }

    static QPixmap EmptyStateIllustration(bool dark = true) {
        QPixmap logo(QStringLiteral(":/logo.png"));
        if (!logo.isNull()) {
            return logo.scaled(96, 96, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        }
        QString bg = dark ? QStringLiteral("#161B21") : QStringLiteral("#EAE4D7");
        QString stroke = dark ? QStringLiteral("#2D3642") : QStringLiteral("#C8BFA8");
        QString svg = QStringLiteral(
            "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 180 120\" fill=\"none\">"
            "<rect x=\"22\" y=\"20\" width=\"136\" height=\"82\" rx=\"12\" fill=\"%1\" stroke=\"%2\" stroke-width=\"2\"/>"
            "<circle cx=\"90\" cy=\"61\" r=\"22\" fill=\"#0D8262\" fill-opacity=\"0.16\" stroke=\"#10B981\" stroke-width=\"2\"/>"
            "<path d=\"M90 51v18M83 62l7 7 7-7\" stroke=\"#10B981\" stroke-width=\"2.4\" stroke-linecap=\"round\" stroke-linejoin=\"round\"/>"
            "</svg>").arg(bg, stroke);
        QSvgRenderer renderer(svg.toUtf8());
        QPixmap pm(180, 120);
        pm.fill(Qt::transparent);
        QPainter p(&pm);
        p.setRenderHint(QPainter::Antialiasing);
        renderer.render(&p);
        return pm;
    }
};

} // namespace dope::ui
