#include "AboutDialog.hpp"
#include "ui/IconProvider.hpp"
#include "ui/Win32Chrome.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"

#include <QVBoxLayout>
#include <QHBoxLayout>
#include <QTabWidget>
#include <QLabel>
#include <QPushButton>
#include <QPlainTextEdit>
#include <QFrame>
#include <QPainter>
#include <QDesktopServices>
#include <QUrl>
#include <QtGlobal>

namespace dope::ui {

AboutDialog::AboutDialog(QWidget* parent)
    : QDialog(parent) {
    setWindowTitle(QStringLiteral("About DOPE Download Manager"));
    setWindowFlags((windowFlags() & ~Qt::WindowContextHelpButtonHint));
    setFixedSize(720, 490);

    dark_ = Config::Instance().GetString("ui.theme", "obsidian") != "paper";
    ApplyNativeTitleBarTheme(this, dark_);
    if (dark_) {
        backdrop_.load(QStringLiteral(":/art/bg_confirm.jpg"));
    }

    auto* root = new QVBoxLayout(this);
    root->setSpacing(14);
    root->setContentsMargins(20, 18, 20, 18);

    // Header strip with Sly Anime Globe logo + crisp formal title
    auto* topRow = new QHBoxLayout();
    topRow->setSpacing(12);

    auto* logoLbl = new QLabel(this);
    logoLbl->setFixedSize(48, 48);
    logoLbl->setPixmap(QPixmap(QStringLiteral(":/logo.png")).scaled(46, 46, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    topRow->addWidget(logoLbl);

    auto* titleCol = new QVBoxLayout();
    titleCol->setSpacing(2);
    auto* appTitle = new QLabel(QStringLiteral("DOPE Download Manager (64-bit)"), this);
    appTitle->setStyleSheet(QStringLiteral("font-size: 18px; font-weight: 800; background: transparent;"));
    auto* appSub = new QLabel(QStringLiteral("A simpler way to download, manage, and keep your files."), this);
    appSub->setStyleSheet(dark_
        ? QStringLiteral("font-size: 12px; color: #94A3B8; background: transparent;")
        : QStringLiteral("font-size: 12px; color: #57534E; background: transparent;"));
    titleCol->addWidget(appTitle);
    titleCol->addWidget(appSub);
    topRow->addLayout(titleCol, 1);

    auto* badge = new QLabel(QStringLiteral("GPL-3.0"), this);
    badge->setStyleSheet(dark_
        ? QStringLiteral("font-size: 11px; font-weight: 700; color: #34D399; background: rgba(13, 130, 98, 45); border: 1px solid rgba(16, 185, 129, 120); border-radius: 5px; padding: 4px 9px;")
        : QStringLiteral("font-size: 11px; font-weight: 700; color: #047857; background: #ECFDF5; border: 1px solid #A7F3D0; border-radius: 5px; padding: 4px 9px;"));
    topRow->addWidget(badge, 0, Qt::AlignVCenter);
    root->addLayout(topRow);

    // Tabbed body
    auto* tabs = new QTabWidget(this);

    // Tab 1: About
    auto* aboutTab = new QWidget(this);
    auto* aboutRow = new QHBoxLayout(aboutTab);
    aboutRow->setContentsMargins(14, 14, 14, 14);
    aboutRow->setSpacing(18);

    auto* artFrame = new QFrame(aboutTab);
    artFrame->setFixedSize(236, 260);
    artFrame->setStyleSheet(dark_
        ? QStringLiteral(
            "QFrame { background: qradialgradient(cx:0.5, cy:0.48, radius:0.65, stop:0 #102622, stop:1 #0B0E13); "
            "border: 1px solid #23333A; border-radius: 12px; }")
        : QStringLiteral(
            "QFrame { background: #F5F2EA; border: 1px solid #D6CFC0; border-radius: 12px; }"));
    auto* artLay = new QVBoxLayout(artFrame);
    artLay->setContentsMargins(10, 10, 10, 10);
    auto* artLbl = new QLabel(artFrame);
    artLbl->setAlignment(Qt::AlignCenter);
    artLbl->setStyleSheet(QStringLiteral("border: none; background: transparent;"));
    QPixmap heroArt(QStringLiteral(":/art/about_gamer_badge.png"));
    if (!heroArt.isNull()) {
        artLbl->setPixmap(heroArt.scaled(214, 214, Qt::KeepAspectRatio, Qt::SmoothTransformation));
    }
    artLay->addWidget(artLbl);
    aboutRow->addWidget(artFrame, 0, Qt::AlignVCenter);

    auto* infoCol = new QVBoxLayout();
    infoCol->setSpacing(10);

    auto* desc = new QLabel(
        QStringLiteral(
            "DOPE Download Manager makes downloading large files simple and reliable. Pause, resume, "
            "and manage your downloads, capture videos from your browser, and handle torrents, all from one place.\n\n"
            "Built for people who want more control over their downloads without the clutter. "
            "Free, open-source, and made to stay out of your way."),
        aboutTab);
    desc->setWordWrap(true);
    desc->setStyleSheet(dark_
        ? QStringLiteral("font-size: 12.5px; line-height: 1.5; color: #E2E8F0; background: transparent;")
        : QStringLiteral("font-size: 12.5px; line-height: 1.5; color: #1C1917; background: transparent;"));
    infoCol->addWidget(desc);

    auto* metaCard = new QFrame(aboutTab);
    metaCard->setStyleSheet(dark_
        ? QStringLiteral("QFrame { background-color: rgba(18, 24, 32, 210); border: 1px solid #25303E; border-radius: 8px; }")
        : QStringLiteral("QFrame { background-color: #FFFDF8; border: 1px solid #D6CFC0; border-radius: 8px; }"));
    auto* metaLay = new QVBoxLayout(metaCard);
    metaLay->setContentsMargins(12, 10, 12, 10);
    metaLay->setSpacing(6);

    auto addMetaRow = [&](const QString& label, const QString& text, const QString& url = QString()) {
        auto* r = new QHBoxLayout();
        auto* k = new QLabel(label, metaCard);
        k->setFixedWidth(84);
        k->setStyleSheet(dark_
            ? QStringLiteral("color: #94A3B8; font-weight: 600; font-size: 12px; border: none; background: transparent;")
            : QStringLiteral("color: #57534E; font-weight: 600; font-size: 12px; border: none; background: transparent;"));
        const QString valColor = dark_ ? QStringLiteral("#34D399") : QStringLiteral("#047857");
        const QString plainColor = dark_ ? QStringLiteral("#E2E8F0") : QStringLiteral("#1C1917");
        QLabel* v = nullptr;
        if (!url.isEmpty()) {
            v = new QLabel(QString("<a href=\"%1\" style=\"color:%2; text-decoration:none; font-weight:600;\">%3</a>").arg(url, valColor, text), metaCard);
            v->setOpenExternalLinks(true);
        } else {
            v = new QLabel(text, metaCard);
            v->setStyleSheet(QString("font-size: 12px; color: %1; border: none; background: transparent;").arg(plainColor));
        }
        v->setWordWrap(true);
        if (!url.isEmpty()) {
            v->setStyleSheet(QStringLiteral("font-size: 12px; border: none; background: transparent;"));
        }
        r->addWidget(k);
        r->addWidget(v, 1);
        metaLay->addLayout(r);
    };

    addMetaRow(QStringLiteral("Version:"), QStringLiteral(DOPE_VERSION_TAG));
    addMetaRow(QStringLiteral("Created by:"), QStringLiteral("Rashid Ali"), QStringLiteral("https://github.com/Dopevibe/dope"));
    addMetaRow(QStringLiteral("License:"), QStringLiteral("GNU GPL-3.0"), QStringLiteral("https://www.gnu.org/licenses/gpl-3.0.html"));
    addMetaRow(QStringLiteral("Privacy:"), QStringLiteral("Your downloads stay yours. No tracking, no ads."));

    infoCol->addWidget(metaCard);
    infoCol->addStretch();
    aboutRow->addLayout(infoCol, 1);
    tabs->addTab(aboutTab, QStringLiteral("About"));

    // Tab 2: Credits
    auto* creditsTab = new QPlainTextEdit(this);
    creditsTab->setReadOnly(true);
    creditsTab->setPlainText(QStringLiteral(
        "DOPE Download Manager — Open Source Components & Credits\n"
        "========================================================\n\n"
        "• Qt 6 (LGPLv3 / GPLv3) — Native Windows desktop interface\n"
        "• libcurl (MIT/curl) — Multi-connection HTTP/HTTPS engine with Windows Schannel TLS\n"
        "• libtorrent-rasterbar 2.0 (BSD-3-Clause) — BitTorrent protocol, DHT, PEX, uTP, fastresume\n"
        "• SQLite 3 (Public Domain) — Embedded crash-safe queue & segment state database\n"
        "• yt-dlp & FFmpeg — Adaptive HLS/DASH video and audio stream remuxing\n"
        "• Browser Integration — Native Messaging companion for Chrome, Brave, Edge, and Firefox\n"));
    tabs->addTab(creditsTab, QStringLiteral("Credits"));

    // Tab 3: License
    auto* licenseTab = new QPlainTextEdit(this);
    licenseTab->setReadOnly(true);
    licenseTab->setPlainText(QStringLiteral(
        "GNU GENERAL PUBLIC LICENSE — Version 3\n\n"
        "DOPE Download Manager is free software: you can redistribute it and/or modify it "
        "under the terms of the GNU General Public License as published by the Free Software "
        "Foundation, either version 3 of the License, or (at your option) any later version.\n\n"
        "This program is distributed in the hope that it will be useful, but WITHOUT ANY WARRANTY; "
        "without even the implied warranty of MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. "
        "See the GNU General Public License for more details.\n"));
    tabs->addTab(licenseTab, QStringLiteral("License"));

    // Tab 4: Build Info
    auto* buildTab = new QPlainTextEdit(this);
    buildTab->setReadOnly(true);
    buildTab->setPlainText(QString(
        "Application:    DOPE Download Manager\n"
        "Architecture:   Windows x86_64 (C++20)\n"
        "Qt Runtime:     Qt %1\n"
        "TLS Backend:    Windows Native Schannel\n"
        "Storage Engine: NTFS Sparse + Double-Buffered 16 MB Pipelined exFAT Merge\n"
        "Database:       SQLite WAL Mode\n")
        .arg(QString::fromLatin1(qVersion())));
    tabs->addTab(buildTab, QStringLiteral("Build Info"));

    root->addWidget(tabs, 1);

    auto* btnRow = new QHBoxLayout();
    btnRow->addStretch();
    auto* closeBtn = new QPushButton(QStringLiteral("Close"), this);
    closeBtn->setObjectName(QStringLiteral("primaryButton"));
    closeBtn->setDefault(true);
    connect(closeBtn, &QPushButton::clicked, this, &QDialog::accept);
    btnRow->addWidget(closeBtn);
    root->addLayout(btnRow);
}

void AboutDialog::paintEvent(QPaintEvent* event) {
    if (dark_ && !backdrop_.isNull()) {
        QPainter p(this);
        PaintObsidianBackdrop(p, rect(), backdrop_, 0.45);
    } else {
        QDialog::paintEvent(event);
    }
}

} // namespace dope::ui
