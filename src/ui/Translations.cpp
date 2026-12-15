#include "Translations.hpp"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QLibraryInfo>
#include <QLocale>
#include <QTranslator>

#include <algorithm>

namespace dope::ui {

namespace {

// Compiled .qm files are embedded by qt_add_translations() under this prefix (see CMakeLists.txt).
constexpr const char* kTranslationsResourceDir = ":/i18n";
constexpr const char* kTranslationPrefix = "dope_";

QString LanguageDisplayName(const QString& code) {
    const QLocale locale(code);
    QString name = locale.nativeLanguageName();
    if (name.isEmpty()) return code;
    name[0] = name[0].toUpper();
    // Show the region only when the translation is region-specific (e.g. pt_BR).
    if (code.contains(QLatin1Char('_'))) {
        const QString territory = locale.nativeTerritoryName();
        if (!territory.isEmpty()) name += QStringLiteral(" (%1)").arg(territory);
    }
    return name;
}

bool IsEnglish(const QString& qmLanguage) {
    return qmLanguage.isEmpty() || QLocale(qmLanguage).language() == QLocale::English;
}

} // namespace

QList<LanguageOption> AvailableLanguages() {
    QList<LanguageOption> languages;
    languages.append({QString::fromLatin1(kLanguageSystem),
                      QCoreApplication::translate("dope::ui::Translations", "System default")});
    languages.append({QString::fromLatin1(kLanguageEnglish), QStringLiteral("English")});

    QList<LanguageOption> translated;
    const QStringList qmFiles = QDir(QString::fromLatin1(kTranslationsResourceDir))
                                    .entryList({QStringLiteral("dope_*.qm")}, QDir::Files);
    for (const QString& file : qmFiles) {
        const QString code = QFileInfo(file).completeBaseName().mid(int(qstrlen(kTranslationPrefix)));
        if (code.isEmpty() || code == QLatin1String(kLanguageEnglish)) continue;
        translated.append({code, LanguageDisplayName(code)});
    }
    std::sort(translated.begin(), translated.end(), [](const LanguageOption& a, const LanguageOption& b) {
        return QString::localeAwareCompare(a.displayName, b.displayName) < 0;
    });

    languages.append(translated);
    return languages;
}

bool InstallTranslators(QCoreApplication& app, const QString& languageSetting) {
    if (languageSetting == QLatin1String(kLanguageEnglish)) return false;

    // "system" (or an unset value) follows the OS UI language list; anything else is a locale name.
    const bool followSystem = languageSetting.isEmpty() || languageSetting == QLatin1String(kLanguageSystem);
    const QLocale locale = followSystem ? QLocale::system() : QLocale(languageSetting);

    auto* dopeTranslator = new QTranslator(&app);
    if (!dopeTranslator->load(locale, QStringLiteral("dope"), QStringLiteral("_"),
                              QString::fromLatin1(kTranslationsResourceDir))) {
        delete dopeTranslator;
        return false;
    }
    // The language DOPE actually resolved to, e.g. "de" when the OS list is [en-US, de-DE] and only
    // dope_de.qm exists. Qt's own strings (dialog buttons, file pickers) must use the same language.
    const QString resolved = dopeTranslator->language();
    if (IsEnglish(resolved)) {
        delete dopeTranslator;  // source strings are already English
        return false;
    }
    app.installTranslator(dopeTranslator);

    // Qt's own translations ship with Qt (or next to the executable after windeployqt). Optional.
    const QStringList qtDirs = {
        QLibraryInfo::path(QLibraryInfo::TranslationsPath),
        QCoreApplication::applicationDirPath() + QStringLiteral("/translations"),
    };
    for (const QString& dir : qtDirs) {
        auto* qtTranslator = new QTranslator(&app);
        if (qtTranslator->load(QLocale(resolved), QStringLiteral("qtbase"), QStringLiteral("_"), dir)) {
            app.installTranslator(qtTranslator);
            break;
        }
        delete qtTranslator;
    }
    return true;
}

} // namespace dope::ui
