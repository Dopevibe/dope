#pragma once

#include <QDialog>
#include <QTabWidget>
#include <QLineEdit>
#include <QSpinBox>
#include <QCheckBox>
#include <QComboBox>

namespace dope::ui {

class SettingsDialog : public QDialog {
    Q_OBJECT

public:
    explicit SettingsDialog(QWidget* parent = nullptr);

    void LoadSettings();
    void SaveSettings();

signals:
    void ThemeChanged(const QString& themeName);

private:
    void SetupGeneralTab(QWidget* page);
    void SetupDownloadsTab(QWidget* page);
    void SetupConnectionsTab(QWidget* page);
    void SetupCategoriesTab(QWidget* page);
    void SetupBitTorrentTab(QWidget* page);
    void SetupBrowserTab(QWidget* page);
    void SetupAboutTab(QWidget* page);

    QTabWidget* tabs_{nullptr};

    QComboBox* themeCombo_{nullptr};
    QComboBox* languageCombo_{nullptr};
    QLineEdit* defaultDirEdit_{nullptr};
    QSpinBox* maxActiveTasksSpin_{nullptr};
    QSpinBox* maxConnsPerTaskSpin_{nullptr};
    QSpinBox* globalDownLimitSpin_{nullptr};
    QSpinBox* globalUpLimitSpin_{nullptr};
    QSpinBox* torrentPortSpin_{nullptr};
    QSpinBox* autoVerifyMaxMbSpin_{nullptr};
    QCheckBox* enableDhtCheck_{nullptr};
    QCheckBox* enablePexCheck_{nullptr};
    QCheckBox* startMinimizedCheck_{nullptr};
    QCheckBox* minimizeToTrayCheck_{nullptr};
    QCheckBox* closeToTrayCheck_{nullptr};
    QCheckBox* autoSniffClipboardCheck_{nullptr};
    QCheckBox* confirmBrowserDownloadCheck_{nullptr};
    QCheckBox* showCompleteDialogCheck_{nullptr};
    QCheckBox* minimizeProgressToTrayCheck_{nullptr};
    QCheckBox* floatingButtonCheck_{nullptr};
    QCheckBox* autoVerifyHashCheck_{nullptr};

    QLineEdit* catVideoEdit_{nullptr};
    QLineEdit* catGamesEdit_{nullptr};
    QLineEdit* catProgramsEdit_{nullptr};
    QLineEdit* catMusicEdit_{nullptr};
    QLineEdit* catDocsEdit_{nullptr};
    QLineEdit* catGeneralEdit_{nullptr};
};

} // namespace dope::ui
