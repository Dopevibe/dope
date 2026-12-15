#pragma once

#include <QList>
#include <QString>

class QCoreApplication;

namespace dope::ui {

// Language codes stored in the "ui.language" config key.
inline constexpr const char* kLanguageSystem = "system";  // follow the OS UI language
inline constexpr const char* kLanguageEnglish = "en";     // built-in source language

struct LanguageOption {
    QString code;         // "system", "en", or a Qt locale name such as "de" / "pt_BR"
    QString displayName;  // shown in the Settings language selector
};

// "System default", English, then every compiled translation embedded under :/i18n.
QList<LanguageOption> AvailableLanguages();

// Loads DOPE's translation (and Qt's own, when deployed) for the "ui.language"
// setting and installs it on the application. Call once, before any window is built.
// Returns true if a DOPE translation was installed.
bool InstallTranslators(QCoreApplication& app, const QString& languageSetting);

} // namespace dope::ui
