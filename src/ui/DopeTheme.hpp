#pragma once

#include <QString>

namespace dope::ui {

class DopeTheme {
public:
    static bool IsDarkTheme(const QString& themeName = QStringLiteral("obsidian")) {
        return themeName.compare(QStringLiteral("paper"), Qt::CaseInsensitive) != 0;
    }

    static QString GetStylesheet(const QString& themeName = QStringLiteral("obsidian")) {
        if (!IsDarkTheme(themeName)) {
            return GetPaperStylesheet();
        }
        return GetObsidianStylesheet();
    }

    static QString GetObsidianStylesheet() {
        return QStringLiteral(R"QSS(
            QMainWindow, QDialog {
                background-color: #101215;
                color: #F0EFEA;
                font-family: "Segoe UI", "Inter", system-ui, sans-serif;
                font-size: 12.5px;
            }
            QWidget {
                color: #F0EFEA;
                font-family: "Segoe UI", "Inter", system-ui, sans-serif;
                font-size: 12.5px;
            }
            QMenuBar {
                background-color: #121519;
                color: #C7CBD3;
                border-bottom: 1px solid #222730;
                padding: 2px 6px;
            }
            QMenuBar::item {
                background: transparent;
                padding: 5px 10px;
                border-radius: 4px;
            }
            QMenuBar::item:selected {
                background-color: #1D222B;
                color: #F0EFEA;
            }
            QToolBar {
                background-color: #14171B;
                border: none;
                border-bottom: 1px solid #232831;
                padding: 7px 12px;
                spacing: 8px;
            }
            QToolButton {
                background-color: #1A1E25;
                border: 1px solid #282F3A;
                border-radius: 6px;
                padding: 5px 13px;
                color: #E7E6E1;
                font-weight: 600;
                font-size: 12px;
                min-height: 25px;
            }
            QToolButton[popupMode="1"] {
                padding: 5px 34px 5px 13px;
            }
            QToolButton[popupMode="2"] {
                padding: 5px 28px 5px 13px;
            }
            QToolButton::menu-indicator {
                subcontrol-origin: padding;
                subcontrol-position: right center;
                right: 9px;
                width: 9px;
                height: 9px;
            }
            QToolButton::menu-button {
                subcontrol-origin: border;
                subcontrol-position: top right;
                border: none;
                border-left: 1px solid rgba(255, 255, 255, 0.14);
                width: 24px;
                border-top-right-radius: 5px;
                border-bottom-right-radius: 5px;
                background: transparent;
            }
            QToolButton::menu-button:hover {
                background-color: rgba(255, 255, 255, 0.08);
            }
            QToolButton::menu-arrow {
                subcontrol-origin: content;
                subcontrol-position: center;
                width: 9px;
                height: 9px;
            }
            QToolButton:hover {
                background-color: #222832;
                border-color: #36404F;
            }
            QToolButton:pressed {
                background-color: #161A20;
            }
            QToolButton:disabled {
                color: #555E6B;
                border-color: #1E232B;
                background-color: #14171C;
            }
            QToolButton#primaryToolButton {
                background-color: #0D8262;
                border: 1px solid #10B981;
                color: #FFFFFF;
            }
            QToolButton#primaryToolButton:hover {
                background-color: #0F9671;
            }
            QToolButton#dangerToolButton {
                background-color: #24161A;
                border: 1px solid #5B2331;
                color: #FDA4AF;
            }
            QToolButton#dangerToolButton:hover {
                background-color: #361C24;
                border-color: #E11D48;
                color: #FFFFFF;
            }
            QPushButton {
                background-color: #1B2028;
                border: 1px solid #2C333F;
                border-radius: 5px;
                padding: 6px 14px;
                color: #F0EFEA;
                font-weight: 600;
                min-height: 20px;
            }
            QPushButton:hover {
                background-color: #242B36;
                border-color: #3C4657;
            }
            QPushButton:pressed {
                background-color: #151920;
            }
            QPushButton:disabled {
                color: #565F6D;
                background-color: #15181E;
                border-color: #20252E;
            }
            QPushButton#primaryButton {
                background-color: #0D8262;
                border: 1px solid #10B981;
                color: #FFFFFF;
            }
            QPushButton#primaryButton:hover {
                background-color: #0F9671;
            }
            QPushButton#dangerButton {
                background-color: #9F1239;
                border: 1px solid #E11D48;
                color: #FFFFFF;
            }
            QPushButton#dangerButton:hover {
                background-color: #BE123C;
            }
            QPushButton#pillButton {
                background-color: #171B22;
                border: 1px solid #2B323D;
                border-radius: 4px;
                padding: 3px 9px;
                font-size: 11px;
                font-weight: 600;
                color: #B8C0CC;
                min-height: 16px;
            }
            QPushButton#pillButton:hover {
                background-color: #212731;
                border-color: #10B981;
                color: #34D399;
            }
            QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox {
                background-color: #14171C;
                border: 1px solid #282F3A;
                border-radius: 5px;
                padding: 6px 10px;
                color: #F0EFEA;
                selection-background-color: #0D8262;
            }
            QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus {
                border: 1px solid #10B981;
                background-color: #161A20;
            }
            QLineEdit:read-only, QLineEdit:read-only:focus {
                color: #A6B0BE;
                background-color: #12151A;
                border: 1px solid #262D38;
            }
            QCheckBox {
                spacing: 8px;
                color: #DCE2EC;
                font-size: 12.5px;
            }
            QCheckBox::indicator {
                width: 16px;
                height: 16px;
                border-radius: 4px;
                border: 1px solid #3A4556;
                background-color: #151A22;
            }
            QCheckBox::indicator:hover {
                border-color: #10B981;
                background-color: #1A222C;
            }
            QCheckBox::indicator:checked {
                border: 1px solid #10B981;
                background-color: #0D8262;
                image: url(:/icons/studio/completed.png);
            }
            QCheckBox::indicator:disabled {
                border-color: #252C37;
                background-color: #12151B;
            }
            QPushButton::menu-indicator {
                subcontrol-origin: padding;
                subcontrol-position: right center;
                right: 8px;
                width: 9px;
                height: 9px;
            }
            QComboBox::drop-down {
                border: none;
                width: 24px;
            }
            QComboBox QAbstractItemView {
                background-color: #171B21;
                border: 1px solid #2C333F;
                selection-background-color: #0D8262;
                color: #F0EFEA;
            }
            QListWidget#sidebarList {
                background-color: #13161A;
                border: none;
                outline: none;
                padding: 4px 6px;
            }
            QListWidget#sidebarList::item {
                padding: 7px 10px;
                border-radius: 5px;
                margin: 1px 0px;
                color: #9CA3AF;
                font-weight: 500;
            }
            QListWidget#sidebarList::item:hover {
                background-color: #1B2027;
                color: #F0EFEA;
            }
            QListWidget#sidebarList::item:selected {
                background-color: #182924;
                color: #34D399;
                font-weight: 600;
                border-left: 3px solid #10B981;
            }
            QTableView, QTableWidget, QTreeWidget {
                background-color: #121519;
                alternate-background-color: #15191E;
                border: none;
                gridline-color: #1E232B;
                selection-background-color: #1A2A26;
                selection-color: #FFFFFF;
                outline: none;
            }
            QTableView::item, QTableWidget::item, QTreeWidget::item {
                padding: 5px 8px;
                border-bottom: 1px solid #1B2027;
            }
            QHeaderView::section {
                background-color: #14181D;
                color: #8E96A4;
                font-weight: 600;
                font-size: 11px;
                text-transform: uppercase;
                letter-spacing: 0.4px;
                padding: 7px 8px;
                border: none;
                border-bottom: 1px solid #252B34;
                border-right: 1px solid #1D2229;
            }
            QTabWidget::pane {
                border: none;
                border-top: 1px solid #242A33;
                background-color: #121519;
            }
            QTabBar::tab {
                background-color: transparent;
                color: #8E96A4;
                padding: 8px 14px;
                font-weight: 600;
                font-size: 12px;
                border-bottom: 2px solid transparent;
            }
            QTabBar::tab:hover {
                color: #E7E6E1;
            }
            QTabBar::tab:selected {
                color: #34D399;
                border-bottom: 2px solid #10B981;
            }
            QProgressBar {
                background-color: #1B2028;
                border: 1px solid #29303B;
                border-radius: 5px;
                text-align: center;
                color: #F0EFEA;
                font-weight: 700;
                min-height: 20px;
            }
            QProgressBar::chunk {
                background-color: #0D8262;
                border-radius: 4px;
            }
            QGroupBox {
                border: 1px solid #242A33;
                border-radius: 6px;
                margin-top: 12px;
                padding: 12px 10px 10px 10px;
                font-weight: 600;
                color: #D1D5DB;
                background-color: #14171C;
            }
            QGroupBox::title {
                subcontrol-origin: margin;
                left: 10px;
                padding: 0 6px;
                color: #34D399;
            }
            QMenu {
                background-color: #171B21;
                border: 1px solid #2B323D;
                border-radius: 6px;
                padding: 4px;
            }
            QMenu::item {
                padding: 6px 24px 6px 12px;
                border-radius: 4px;
                color: #E5E7EB;
            }
            QMenu::item:selected {
                background-color: #1A2D27;
                color: #34D399;
            }
            QMenu::separator {
                height: 1px;
                background: #252B34;
                margin: 4px 6px;
            }
            QTextEdit, QPlainTextEdit {
                background-color: #0E1114;
                border: 1px solid #222730;
                border-radius: 5px;
                color: #C7CBD3;
                font-family: "Cascadia Code", "JetBrains Mono", "Consolas", monospace;
                font-size: 11.5px;
            }
            QSplitter::handle {
                background-color: #222730;
            }
            QSplitter::handle:hover {
                background-color: #10B981;
            }
            QStatusBar {
                background-color: #111418;
                border-top: 1px solid #222730;
                color: #8E96A4;
            }
            QScrollBar:vertical {
                background: #111418;
                width: 9px;
                margin: 0px;
            }
            QScrollBar::handle:vertical {
                background: #2B323D;
                border-radius: 4px;
                min-height: 24px;
            }
            QScrollBar::handle:vertical:hover {
                background: #3F4959;
            }
            QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical,
            QScrollBar::add-line:horizontal, QScrollBar::sub-line:horizontal {
                height: 0px;
                width: 0px;
            }
            QScrollBar:horizontal {
                background: #111418;
                height: 9px;
            }
            QScrollBar::handle:horizontal {
                background: #2B323D;
                border-radius: 4px;
                min-width: 24px;
            }
            QFrame#genCard {
                background-color: rgba(16, 21, 28, 215);
                border: 1px solid rgba(52, 66, 82, 165);
                border-radius: 9px;
            }
            QLabel#genHeroTitle {
                font-size: 13.5px;
                font-weight: 700;
                color: #F1F5F9;
                background: transparent;
                border: none;
            }
            QLabel#genCardHeading {
                font-size: 10.5px;
                font-weight: 700;
                color: #34D399;
                letter-spacing: 0.7px;
                background: transparent;
                border: none;
            }
            QLabel#genMetricKey {
                font-size: 11.5px;
                font-weight: 600;
                color: #8E99A8;
                background: transparent;
                border: none;
            }
            QLabel#genMetricVal {
                font-size: 12px;
                font-weight: 600;
                color: #F1F5F9;
                background: transparent;
                border: none;
            }
            QLabel#genMetricMono {
                font-size: 11.5px;
                font-family: "Cascadia Code", "JetBrains Mono", Consolas, monospace;
                color: #DCE4EE;
                background: transparent;
                border: none;
            }
        )QSS");
    }

    static QString GetPaperStylesheet() {
        return QStringLiteral(R"QSS(
            QMainWindow, QDialog {
                background-color: #F4F2ED;
                color: #151515;
                font-family: "Segoe UI", "Inter", system-ui, sans-serif;
                font-size: 12.5px;
            }
            QWidget {
                color: #151515;
                font-family: "Segoe UI", "Inter", system-ui, sans-serif;
                font-size: 12.5px;
            }
            QMenuBar {
                background-color: #EAE4D7;
                color: #151515;
                border-bottom: 1px solid #D4CCB8;
                padding: 2px 6px;
            }
            QMenuBar::item:selected {
                background-color: #DDD4C2;
                border-radius: 4px;
            }
            QToolBar {
                background-color: #EFEAE0;
                border: none;
                border-bottom: 1px solid #D6CEBC;
                padding: 7px 10px;
                spacing: 6px;
            }
            QToolButton {
                background-color: #FFFDF8;
                border: 1px solid #CFC6B4;
                border-radius: 6px;
                padding: 5px 13px;
                color: #151515;
                font-weight: 600;
                min-height: 25px;
            }
            QToolButton[popupMode="1"] {
                padding: 5px 34px 5px 13px;
            }
            QToolButton[popupMode="2"] {
                padding: 5px 28px 5px 13px;
            }
            QToolButton::menu-indicator {
                subcontrol-origin: padding;
                subcontrol-position: right center;
                right: 9px;
                width: 9px;
                height: 9px;
            }
            QToolButton::menu-button {
                subcontrol-origin: border;
                subcontrol-position: top right;
                border: none;
                border-left: 1px solid rgba(0, 0, 0, 0.14);
                width: 24px;
                border-top-right-radius: 5px;
                border-bottom-right-radius: 5px;
                background: transparent;
            }
            QToolButton::menu-button:hover {
                background-color: rgba(0, 0, 0, 0.06);
            }
            QToolButton#dangerToolButton::menu-button {
                border-left: 1px solid rgba(255, 255, 255, 0.28);
            }
            QToolButton#dangerToolButton::menu-button:hover {
                background-color: rgba(255, 255, 255, 0.14);
            }
            QToolButton::menu-arrow {
                subcontrol-origin: content;
                subcontrol-position: center;
                width: 9px;
                height: 9px;
            }
            QToolButton:hover {
                background-color: #F6F1E5;
                border-color: #0D8262;
            }
            QToolButton#primaryToolButton, QPushButton#primaryButton {
                background-color: #0D8262;
                border: 1px solid #09664C;
                color: #FFFFFF;
            }
            QToolButton#primaryToolButton:hover, QPushButton#primaryButton:hover {
                background-color: #09664C;
            }
            QToolButton#dangerToolButton, QPushButton#dangerButton {
                background-color: #BE123C;
                border: 1px solid #9F1239;
                color: #FFFFFF;
            }
            QPushButton {
                background-color: #FFFDF8;
                border: 1px solid #CFC6B4;
                border-radius: 5px;
                padding: 6px 14px;
                color: #151515;
                font-weight: 600;
                min-height: 20px;
            }
            QPushButton:hover {
                background-color: #F6F1E5;
                border-color: #8E8574;
            }
            QPushButton#pillButton {
                background-color: #EFEAE0;
                border: 1px solid #CFC6B4;
                border-radius: 4px;
                padding: 3px 9px;
                font-size: 11px;
                color: #3A3732;
                min-height: 16px;
            }
            QPushButton#pillButton:hover {
                border-color: #0D8262;
                color: #09664C;
            }
            QLineEdit, QComboBox, QSpinBox, QDoubleSpinBox {
                background-color: #FFFDF8;
                border: 1px solid #CFC6B4;
                border-radius: 5px;
                padding: 6px 10px;
                color: #151515;
                selection-background-color: #0D8262;
            }
            QLineEdit:focus, QComboBox:focus, QSpinBox:focus, QDoubleSpinBox:focus {
                border: 1px solid #0D8262;
            }
            QListWidget#sidebarList {
                background-color: #EAE4D7;
                border: none;
                outline: none;
                padding: 4px 6px;
            }
            QListWidget#sidebarList::item {
                padding: 7px 10px;
                border-radius: 5px;
                color: #3A3732;
                font-weight: 500;
            }
            QListWidget#sidebarList::item:hover {
                background-color: #DFD7C6;
            }
            QListWidget#sidebarList::item:selected {
                background-color: #D6ECE4;
                color: #09664C;
                font-weight: 700;
                border-left: 3px solid #0D8262;
            }
            QTableView, QTableWidget, QTreeWidget {
                background-color: #FFFDF8;
                alternate-background-color: #F8F5EE;
                border: none;
                gridline-color: #E5DEC9;
                selection-background-color: #DDF3EB;
                selection-color: #151515;
                outline: none;
            }
            QTableView::item, QTableWidget::item, QTreeWidget::item {
                padding: 5px 8px;
                border-bottom: 1px solid #ECE6D7;
            }
            QHeaderView::section {
                background-color: #EFEAE0;
                color: #5C564D;
                font-weight: 700;
                font-size: 11px;
                text-transform: uppercase;
                padding: 7px 8px;
                border: none;
                border-bottom: 1px solid #D4CCB8;
                border-right: 1px solid #DFD7C6;
            }
            QTabWidget::pane {
                border: none;
                border-top: 1px solid #D4CCB8;
                background-color: #FFFDF8;
            }
            QTabBar::tab {
                background: transparent;
                color: #5C564D;
                padding: 8px 14px;
                font-weight: 600;
                border-bottom: 2px solid transparent;
            }
            QTabBar::tab:selected {
                color: #09664C;
                border-bottom: 2px solid #0D8262;
            }
            QProgressBar {
                background-color: #EAE4D7;
                border: 1px solid #CFC6B4;
                border-radius: 5px;
                text-align: center;
                color: #151515;
                font-weight: 700;
                min-height: 20px;
            }
            QProgressBar::chunk {
                background-color: #0D8262;
                border-radius: 4px;
            }
            QGroupBox {
                border: 1px solid #D4CCB8;
                border-radius: 6px;
                margin-top: 12px;
                padding: 12px 10px 10px 10px;
                font-weight: 600;
                background-color: #F9F6EE;
            }
            QGroupBox::title {
                subcontrol-origin: margin;
                left: 10px;
                padding: 0 6px;
                color: #09664C;
            }
            QMenu {
                background-color: #FFFDF8;
                border: 1px solid #CFC6B4;
                border-radius: 6px;
                padding: 4px;
            }
            QMenu::item:selected {
                background-color: #DDF3EB;
                color: #09664C;
            }
            QTextEdit, QPlainTextEdit {
                background-color: #F8F5EE;
                border: 1px solid #D4CCB8;
                border-radius: 5px;
                color: #151515;
                font-family: "Cascadia Code", "JetBrains Mono", "Consolas", monospace;
                font-size: 11.5px;
            }
            QSplitter::handle {
                background-color: #D4CCB8;
            }
            QStatusBar {
                background-color: #EAE4D7;
                border-top: 1px solid #D4CCB8;
                color: #5C564D;
            }
            QFrame#genCard {
                background-color: #FFFDF8;
                border: 1px solid #D4CCB8;
                border-radius: 9px;
            }
            QLabel#genHeroTitle {
                font-size: 13.5px;
                font-weight: 700;
                color: #151515;
                background: transparent;
                border: none;
            }
            QLabel#genCardHeading {
                font-size: 10.5px;
                font-weight: 700;
                color: #09664C;
                letter-spacing: 0.7px;
                background: transparent;
                border: none;
            }
            QLabel#genMetricKey {
                font-size: 11.5px;
                font-weight: 600;
                color: #6B6356;
                background: transparent;
                border: none;
            }
            QLabel#genMetricVal {
                font-size: 12px;
                font-weight: 600;
                color: #151515;
                background: transparent;
                border: none;
            }
            QLabel#genMetricMono {
                font-size: 11.5px;
                font-family: "Cascadia Code", "JetBrains Mono", Consolas, monospace;
                color: #2A2722;
                background: transparent;
                border: none;
            }
        )QSS");
    }
};

} // namespace dope::ui
