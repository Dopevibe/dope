#ifdef _WIN32
#ifndef _WIN32_WINNT
#define _WIN32_WINNT 0x0A00
#endif
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <shlobj.h>
#endif

#include "core/Application.hpp"
#include "core/DownloadManager.hpp"
#include "ui/MainWindow.hpp"
#include "ui/Translations.hpp"
#include "ui/dialogs/AddUrlDialog.hpp"
#include "ui/dialogs/AddTorrentDialog.hpp"
#include "ui/dialogs/SettingsDialog.hpp"
#include "ui/dialogs/MediaSelectionDialog.hpp"
#include "ui/dialogs/DownloadProgressDialog.hpp"
#include "ui/dialogs/DownloadCompleteDialog.hpp"
#include "ui/dialogs/DeleteConfirmDialog.hpp"
#include "ui/dialogs/AboutDialog.hpp"
#include "common/Logger.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"
#include "ui/dialogs/DownloadConfirmDialog.hpp"
#include <QApplication>
#include <QIcon>
#include <QDir>
#include <QPixmap>
#include <QLocalSocket>
#include <QJsonObject>
#include <QJsonDocument>
#include <QSettings>
#include <QDir>
#include <iostream>
#include <cstdio>
#include <chrono>
#include <thread>

namespace {
#ifdef _WIN32
void AttachParentConsoleForCli() {
    if (AttachConsole(ATTACH_PARENT_PROCESS)) {
        FILE* fpOut = nullptr;
        FILE* fpErr = nullptr;
        freopen_s(&fpOut, "CONOUT$", "w", stdout);
        freopen_s(&fpErr, "CONOUT$", "w", stderr);
    }
}
void RegisterWindowsShellAssociations() {
    QString exePath = QDir::toNativeSeparators(QCoreApplication::applicationFilePath());
    QString iconRef = QString("\"%1\",0").arg(exePath);
    QString cmd = QString("\"%1\" \"%2\"").arg(exePath, "%1");

    // 1. Named ProgIDs (required by Windows 10/11 "How do you want to open this?" Pick-an-app dialog)
    {
        QSettings progMag("HKEY_CURRENT_USER\\Software\\Classes\\DOPE.Magnet", QSettings::NativeFormat);
        progMag.setValue(".", "DOPE Download Manager — Magnet Link");
        progMag.setValue("URL Protocol", "");
        progMag.setValue("FriendlyTypeName", "DOPE Magnet Link");
        progMag.setValue("DefaultIcon/.", iconRef);
        progMag.setValue("shell/open/command/.", cmd);

        QSettings progTor("HKEY_CURRENT_USER\\Software\\Classes\\DOPE.Torrent", QSettings::NativeFormat);
        progTor.setValue(".", "DOPE Download Manager — Torrent File");
        progTor.setValue("FriendlyTypeName", "DOPE Torrent File");
        progTor.setValue("DefaultIcon/.", iconRef);
        progTor.setValue("shell/open/command/.", cmd);
    }

    // 2. Register Applications\dope.exe so Windows shell displays friendly app name & icon
    {
        QSettings appKey("HKEY_CURRENT_USER\\Software\\Classes\\Applications\\dope.exe", QSettings::NativeFormat);
        appKey.setValue("FriendlyAppName", "DOPE Download Manager");
        appKey.setValue("DefaultIcon/.", iconRef);
        appKey.setValue("shell/open/FriendlyAppName", "DOPE Download Manager");
        appKey.setValue("shell/open/command/.", cmd);
        appKey.setValue("SupportedTypes/.torrent", "");
    }

    // 3. Register Windows 10/11 RegisteredApplications + Capabilities\URLAssociations & FileAssociations
    {
        QSettings caps("HKEY_CURRENT_USER\\Software\\DOPE\\Capabilities", QSettings::NativeFormat);
        caps.setValue("ApplicationName", "DOPE Download Manager");
        caps.setValue("ApplicationDescription", "High-speed multi-connection, media, and BitTorrent download manager.");
        caps.setValue("ApplicationIcon", iconRef);
        caps.setValue("URLAssociations/magnet", "DOPE.Magnet");
        caps.setValue("FileAssociations/.torrent", "DOPE.Torrent");

        QSettings regApps("HKEY_CURRENT_USER\\Software\\RegisteredApplications", QSettings::NativeFormat);
        regApps.setValue("DOPE Download Manager", "Software\\DOPE\\Capabilities");
    }

    // 4. Add DOPE to OpenWithProgids for .torrent and ensure magnet protocol fallback exists
    {
        QSettings extOpen("HKEY_CURRENT_USER\\Software\\Classes\\.torrent\\OpenWithProgids", QSettings::NativeFormat);
        extOpen.setValue("DOPE.Torrent", "");

        QSettings regMagnet("HKEY_CURRENT_USER\\Software\\Classes\\magnet", QSettings::NativeFormat);
        if (regMagnet.value("shell/open/command/.").toString().isEmpty()) {
            regMagnet.setValue(".", "URL:BitTorrent Magnet URL");
            regMagnet.setValue("URL Protocol", "");
            regMagnet.setValue("DefaultIcon/.", iconRef);
            regMagnet.setValue("shell/open/command/.", cmd);
        }
    }

    SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
}
#endif
void EnableDpiAwareness() {
#ifdef _WIN32
    HMODULE user32 = GetModuleHandleW(L"user32.dll");
    if (user32) {
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wcast-function-type"
        typedef BOOL (WINAPI *SetProcessDpiAwarenessContextProc)(DPI_AWARENESS_CONTEXT);
        auto setDpiContext = reinterpret_cast<SetProcessDpiAwarenessContextProc>(
            reinterpret_cast<void*>(GetProcAddress(user32, "SetProcessDpiAwarenessContext")));
        if (setDpiContext) {
            setDpiContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
        }
#pragma GCC diagnostic pop
    }
#endif
}
}

int main(int argc, char* argv[]) {
    // Attach to parent console ONLY for explicit CLI invocations (never spawns a black CMD window on GUI/magnet launch)
    bool startMinimizedFlag = false;
    bool wantsCliConsole = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--version" || arg == "-v" || arg == "--help" || arg == "-h" ||
            arg == "--cli-download" || arg == "--cli-resume" || arg == "--daemon" ||
            arg == "--screenshot" || arg == "--screenshot-all") {
            wantsCliConsole = true;
            break;
        }
    }
#ifdef _WIN32
    if (wantsCliConsole) {
        AttachParentConsoleForCli();
    }
#else
    (void)wantsCliConsole;
#endif
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--version" || arg == "-v") {
            std::cout << "DOPE Download Manager " << DOPE_VERSION_TAG << "\n";
            std::cout << "Platform: Windows 10/11\n";
            std::cout << "License: GPL-3.0-or-later\n";
            return 0;
        } else if (arg == "--help" || arg == "-h") {
            std::cout << "DOPE Download Manager " << DOPE_VERSION_TAG << "\n";
            std::cout << "Usage: dope [options]\n";
            std::cout << "  -v, --version    Display version information\n";
            std::cout << "  -h, --help       Display this help message\n";
            std::cout << "  --minimized      Start silently in Windows system tray\n";
            std::cout << "  --tray           Alias for --minimized\n";
            std::cout << "  --daemon         Run headless background download daemon\n";
            return 0;
        } else if (arg == "--minimized" || arg == "--tray") {
            startMinimizedFlag = true;
        }
    }

    EnableDpiAwareness();

    // Initialize Qt Desktop Application
    QApplication qtApp(argc, argv);
    qtApp.setApplicationName(QStringLiteral("DOPE"));
    qtApp.setApplicationVersion(QStringLiteral(DOPE_VERSION_STR));
    qtApp.setOrganizationName(QStringLiteral("DOPE-Project"));
    qtApp.setWindowIcon(QIcon(QStringLiteral(":/dope.ico")));
    qtApp.setQuitOnLastWindowClosed(false);

    // Initialize core DOPE engine & database
    auto& app = dope::Application::Instance();
    if (!app.Initialize(argc, argv)) {
        std::cerr << "Fatal: Failed to initialize DOPE core engine.\n";
        return 1;
    }

#ifdef _WIN32
    RegisterWindowsShellAssociations();
#endif

    // Install UI translations now that persisted settings are loaded and before any window is built.
    dope::ui::InstallTranslators(qtApp, QString::fromStdString(dope::Config::Instance().GetString("ui.language", "system")));

    // Check for headless CLI download/resume modes
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--cli-download" && i + 2 < argc) {
            std::string url = argv[++i];
            std::string dest = argv[++i];
            uint64_t exitBytes = 0;
            for (int j = 1; j < argc; ++j) {
                if (std::string(argv[j]) == "--exit-after-bytes" && j + 1 < argc) {
                    exitBytes = std::stoull(argv[j + 1]);
                }
            }

            auto task = dope::DownloadManager::Instance().CreateTask(dope::Protocol::DirectHttp, url, dest);
            if (!task) {
                std::cerr << "Failed to create task\n";
                return 1;
            }
            std::cout << "TASK_ID:" << task->GetId() << std::endl;
            dope::DownloadManager::Instance().StartTask(task->GetId());

            while (true) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                auto prog = task->GetProgress();
                if (exitBytes > 0 && prog.completedBytes >= exitBytes) {
                    std::cout << "Target bytes reached (" << prog.completedBytes << "). Interrupting for recovery test.\n";
                    dope::DownloadManager::Instance().PauseTask(task->GetId());
                    std::this_thread::sleep_for(std::chrono::milliseconds(250));
                    dope::DownloadManager::Instance().Shutdown();
                    return 0;
                }
                if (task->GetState() == dope::DownloadState::Completed) {
                    std::cout << "Download completed successfully.\n";
                    return 0;
                }
                if (task->GetState() == dope::DownloadState::Error) {
                    std::cerr << "Download error: " << task->GetErrorMessage() << "\n";
                    return 2;
                }
            }
        } else if (arg == "--cli-resume" && i + 1 < argc) {
            std::string taskId = argv[++i];
            auto task = dope::DownloadManager::Instance().GetTask(taskId);
            if (!task) {
                std::cerr << "Task not found in database: " << taskId << "\n";
                return 1;
            }
            std::cout << "Restored task from SQLite: [" << taskId << "] state=" 
                      << dope::DownloadStateToString(task->GetState()) << " (" 
                      << task->GetProgress().completedBytes << " / " << task->GetProgress().totalBytes << " bytes)\n";
            dope::DownloadManager::Instance().ResumeTask(taskId);

            while (true) {
                std::this_thread::sleep_for(std::chrono::milliseconds(50));
                if (task->GetState() == dope::DownloadState::Completed) {
                    std::cout << "Resumed download completed successfully.\n";
                    return 0;
                }
                if (task->GetState() == dope::DownloadState::Error) {
                    std::cerr << "Download error: " << task->GetErrorMessage() << "\n";
                    return 2;
                }
            }
        }
    }

    // Check for headless daemon mode
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--daemon") {
            return app.Run();
        }
    }

#ifdef _WIN32
    // Enforce Single-Instance for GUI Desktop App
    bool isCliTool = false;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--screenshot" || arg == "--screenshot-all" || arg == "--cli-download" || arg == "--cli-resume") {
            isCliTool = true;
            break;
        }
    }

    HANDLE hSingleInstanceMutex = nullptr;
    if (!isCliTool) {
        hSingleInstanceMutex = CreateMutexW(nullptr, FALSE, L"Local\\DOPE_SingleInstance_Mutex_v1");
        if (GetLastError() == ERROR_ALREADY_EXISTS) {
            // Forward CLI arguments (torrent file, magnet URI, or download URL) to running DOPE instance
            bool forwardedPayload = false;
            for (int i = 1; i < argc; ++i) {
                std::string arg = argv[i];
                if (arg.rfind("magnet:?", 0) == 0 || (arg.size() >= 8 && arg.substr(arg.size() - 8) == ".torrent")) {
                    QLocalSocket sock;
                    sock.connectToServer("dope_ipc");
                    if (sock.waitForConnected(800)) {
                        QJsonObject fwd;
                        fwd["action"] = "open_torrent";
                        fwd["source"] = QString::fromLocal8Bit(arg.c_str());
                        sock.write(QJsonDocument(fwd).toJson(QJsonDocument::Compact) + "\n");
                        sock.flush();
                        sock.waitForBytesWritten(500);
                        sock.waitForReadyRead(400);
                        forwardedPayload = true;
                    }
                    break;
                } else if (arg.rfind("http://", 0) == 0 || arg.rfind("https://", 0) == 0) {
                    QLocalSocket sock;
                    sock.connectToServer("dope_ipc");
                    if (sock.waitForConnected(800)) {
                        QJsonObject fwd;
                        fwd["action"] = "download";
                        fwd["url"] = QString::fromLocal8Bit(arg.c_str());
                        sock.write(QJsonDocument(fwd).toJson(QJsonDocument::Compact) + "\n");
                        sock.flush();
                        sock.waitForBytesWritten(500);
                        sock.waitForReadyRead(400);
                        forwardedPayload = true;
                    }
                    break;
                }
            }

            if (!startMinimizedFlag && !forwardedPayload) {
                QLocalSocket sock;
                sock.connectToServer("dope_ipc");
                if (sock.waitForConnected(400)) {
                    QJsonObject fwd;
                    fwd["action"] = "show_main";
                    sock.write(QJsonDocument(fwd).toJson(QJsonDocument::Compact) + "\n");
                    sock.flush();
                    sock.waitForBytesWritten(300);
                } else {
                    HWND existingWnd = FindWindowW(nullptr, L"DOPE Download Manager");
                    if (existingWnd) {
                        ShowWindow(existingWnd, SW_RESTORE);
                        SetForegroundWindow(existingWnd);
                    }
                }
            }
            return 0;
        }
    }
#endif

    // Check for screenshot CLI flag for verification and automated visual reporting
    QString screenshotPath;
    QString screenshotAllDir;
    QString dialogName;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--screenshot" && i + 1 < argc) {
            screenshotPath = QString::fromUtf8(argv[i + 1]);
        } else if (arg == "--screenshot-all" && i + 1 < argc) {
            screenshotAllDir = QString::fromUtf8(argv[i + 1]);
        } else if (arg == "--dialog" && i + 1 < argc) {
            dialogName = QString::fromUtf8(argv[i + 1]);
        }
    }

    if (!screenshotPath.isEmpty() || !screenshotAllDir.isEmpty()) {
        qtApp.setQuitOnLastWindowClosed(true);
    }

    // Launch Main Window (stay hidden in system tray when --minimized or ui.start_minimized is active)
    dope::ui::MainWindow mainWindow;
    bool shouldStartHidden = (startMinimizedFlag || dope::Config::Instance().GetBool("ui.start_minimized", false)) &&
                             screenshotPath.isEmpty() && screenshotAllDir.isEmpty();
    if (!shouldStartHidden) {
        mainWindow.show();
    }

    // Check for CLI torrent files, magnet links, or direct URLs
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg.rfind("magnet:?", 0) == 0 || (arg.size() >= 8 && arg.substr(arg.size() - 8) == ".torrent")) {
            mainWindow.AddTorrentSource(QString::fromLocal8Bit(arg.c_str()));
            break;
        } else if ((arg.rfind("http://", 0) == 0 || arg.rfind("https://", 0) == 0) && screenshotPath.isEmpty()) {
            mainWindow.AddDownloadUrl(QString::fromLocal8Bit(arg.c_str()));
            break;
        }
    }

    if (!screenshotAllDir.isEmpty()) {
        QDir().mkpath(screenshotAllDir);

        // If launched against a clean temporary --data-dir, populate clean public sample transfers (zero personal files)
        if (dope::DownloadManager::Instance().GetAllTasks().empty()) {
            dope::Config::Instance().SetString("downloads.default_path", "C:/Downloads/DOPE");
            auto addDemo = [](dope::Protocol proto, const std::string& url, const std::string& name,
                              const std::string& saveDir, uint64_t done, uint64_t total,
                              uint64_t speed, int conns, dope::DownloadState st, const std::string& storage = "NTFS Sparse") {
                auto t = dope::DownloadManager::Instance().CreateTask(proto, url, saveDir + "/" + name);
                if (!t) return;
                t->SetFileName(name);
                t->SetStorageMode(storage);
                t->SetResumeCapable(1);
                t->ForceState(st);
                t->UpdateProgress(done, total, speed, conns);
                if (proto == dope::Protocol::BitTorrent) {
                    auto p = t->GetProgress();
                    p.seeds = 42;
                    p.peers = 8;
                    p.uploadSpeedBytesPerSec = 1850000ULL;
                    t->SetProgress(p);
                }
            };
            addDemo(dope::Protocol::DirectHttp, "https://releases.ubuntu.com/26.04/ubuntu-26.04-desktop-amd64.iso",
                    "ubuntu-26.04-desktop-amd64.iso", "C:/Downloads/DOPE/Programs",
                    6356551598ULL, 6356551598ULL, 0, 0, dope::DownloadState::Completed);
            addDemo(dope::Protocol::MediaStream, "https://download.blender.org/peach/bigbuckbunny_movies/big-buck-bunny-4k.mp4",
                    "big-buck-bunny-4k.mp4", "C:/Downloads/DOPE/Video",
                    432642457ULL, 432642457ULL, 0, 0, dope::DownloadState::Completed, "Stream Muxer");
            addDemo(dope::Protocol::DirectHttp, "https://download.blender.org/release/Blender4.4/blender-4.4-windows-x64.zip",
                    "blender-4.4-windows-x64.zip", "C:/Downloads/DOPE/Archives",
                    333866598ULL, 333866598ULL, 0, 0, dope::DownloadState::Completed);
            addDemo(dope::Protocol::DirectHttp, "https://fedoraproject.org/releases/42/Fedora-Workstation-Live-x86_64-42.iso",
                    "Fedora-Workstation-Live-42.iso", "C:/Downloads/DOPE/Programs",
                    1718500000ULL, 2512453632ULL, 48200000ULL, 16, dope::DownloadState::Downloading);
            addDemo(dope::Protocol::DirectHttp, "https://static.rust-lang.org/dist/rust-1.88.0-x86_64-pc-windows-msvc.msi",
                    "rust-1.88.0-x86_64.msi", "C:/Downloads/DOPE/Programs",
                    149002649ULL, 149002649ULL, 0, 0, dope::DownloadState::Completed);
            addDemo(dope::Protocol::MediaStream, "https://cdn.example.org/audio/podcast-episode-42.mp3",
                    "podcast-episode-42.mp3", "C:/Downloads/DOPE/Audio",
                    50541363ULL, 50541363ULL, 0, 0, dope::DownloadState::Completed, "Direct Storage");
            addDemo(dope::Protocol::BitTorrent, "magnet:?xt=urn:btih:5D68C99FA03A5D4654905D2E1CA4C6403A4EEEE0&dn=archlinux-2026.03-x86_64.iso",
                    "archlinux-2026.03-x86_64.iso", "C:/Downloads/DOPE/Torrents",
                    1267015352ULL, 1267015352ULL, 0, 12, dope::DownloadState::Seeding, "BitTorrent Swarm");
            addDemo(dope::Protocol::DirectHttp, "https://cdn.example.org/docs/open-source-guide-2026.pdf",
                    "open-source-guide-2026.pdf", "C:/Downloads/DOPE/Documents",
                    15518924ULL, 15518924ULL, 0, 0, dope::DownloadState::Completed);
        }

        for (int i = 0; i < 4; ++i) qtApp.processEvents();
        mainWindow.grab().save(screenshotAllDir + "/main_obsidian.png", "PNG");

        dope::ui::DownloadConfirmDialog confirmDlg(
            "https://releases.ubuntu.com/26.04/ubuntu-26.04-desktop-amd64.iso",
            "ubuntu-26.04-desktop-amd64.iso",
            "C:/Downloads/DOPE",
            false,
            6356551598ULL,
            "Direct",
            "ISO",
            &mainWindow);
        confirmDlg.show();
        qtApp.processEvents();
        confirmDlg.grab().save(screenshotAllDir + "/confirm_dialog.png", "PNG");
        confirmDlg.close();

        dope::ui::DownloadCompleteDialog completeDlg(
            "https://download.blender.org/peach/bigbuckbunny_movies/big-buck-bunny-4k.mp4",
            "C:/Downloads/DOPE/Video/big-buck-bunny-4k.mp4",
            432642457ULL,
            &mainWindow);
        completeDlg.show();
        qtApp.processEvents();
        completeDlg.grab().save(screenshotAllDir + "/complete_dialog.png", "PNG");
        completeDlg.close();

        dope::ui::AboutDialog aboutDlg(&mainWindow);
        aboutDlg.show();
        qtApp.processEvents();
        aboutDlg.grab().save(screenshotAllDir + "/about_dialog.png", "PNG");
        aboutDlg.close();

        dope::ui::AddTorrentDialog torDlg(&mainWindow);
        torDlg.SetTorrentSource("magnet:?xt=urn:btih:5D68C99FA03A5D4654905D2E1CA4C6403A4EEEE0&dn=Ubuntu+26.04+LTS+Desktop+amd64");
        torDlg.show();
        qtApp.processEvents();
        torDlg.grab().save(screenshotAllDir + "/add_torrent_dialog.png", "PNG");
        torDlg.close();

        dope::ui::DeleteConfirmDialog delDlg({"blender-4.4-windows-x64.zip"}, false, QString(), &mainWindow);
        delDlg.show();
        qtApp.processEvents();
        delDlg.grab().save(screenshotAllDir + "/remove_dialog.png", "PNG");
        delDlg.close();

        dope::ui::AddUrlDialog addUrlDlg(&mainWindow);
        addUrlDlg.show();
        qtApp.processEvents();
        addUrlDlg.grab().save(screenshotAllDir + "/add_url_dialog.png", "PNG");
        addUrlDlg.close();

        {
            std::vector<dope::MediaStreamCandidate> streams = {
                {"https://cdn.example.org/video/2160p.mp4", "MP4 / AVC", "2160p 4K (60fps)", 432642457ULL, "Big_Buck_Bunny_4K.mp4", "", "", ""},
                {"https://cdn.example.org/video/1080p.mp4", "MP4 / AVC", "1080p Full HD", 155189248ULL, "Big_Buck_Bunny_1080p.mp4", "", "", ""},
                {"https://cdn.example.org/video/720p.mp4", "MP4 / AVC", "720p HD", 71303168ULL, "Big_Buck_Bunny_720p.mp4", "", "", ""},
                {"https://cdn.example.org/video/audio.m4a", "M4A / AAC", "Audio Only (AAC)", 12582912ULL, "Big_Buck_Bunny_Audio.m4a", "", "", ""}
            };
            dope::ui::MediaSelectionDialog mediaDlg("Big Buck Bunny — 4K Open Movie", "https://download.blender.org/peach/bigbuckbunny_movies/", streams, &mainWindow);
            mediaDlg.show();
            qtApp.processEvents();
            mediaDlg.grab().save(screenshotAllDir + "/media_selection_dialog.png", "PNG");
            mediaDlg.close();
        }

        dope::ui::SettingsDialog settingsDlg(&mainWindow);
        settingsDlg.show();
        qtApp.processEvents();
        settingsDlg.grab().save(screenshotAllDir + "/settings_dialog.png", "PNG");
        if (auto* stabs = settingsDlg.findChild<QTabWidget*>()) {
            const std::vector<std::pair<int, QString>> tabShots = {
                {1, "/settings_downloads.png"},
                {2, "/settings_connections.png"},
                {3, "/settings_categories.png"},
                {4, "/settings_bittorrent.png"},
                {5, "/settings_browser.png"},
            };
            for (const auto& [idx, fname] : tabShots) {
                if (idx < stabs->count()) {
                    stabs->setCurrentIndex(idx);
                    qtApp.processEvents();
                    settingsDlg.grab().save(screenshotAllDir + fname, "PNG");
                }
            }
        }
        settingsDlg.close();

        auto task = dope::DownloadManager::Instance().CreateTask(
            dope::Protocol::DirectHttp,
            "https://fedoraproject.org/releases/42/Fedora-Workstation-Live-x86_64-42.iso",
            "C:/Downloads/DOPE/Fedora-Workstation-Live-42.iso");
        if (task) {
            task->SetFileName("Fedora-Workstation-Live-42.iso");
            task->SetStorageMode("Smart Direct");
            task->SetResumeCapable(1);
            task->ForceState(dope::DownloadState::Downloading);
            task->UpdateProgress(1718500000ULL, 2512453632ULL, 48200000ULL, 16);
            dope::ui::DownloadProgressDialog progDlg(task->GetId(), &mainWindow);
            progDlg.show();
            for (int tick = 0; tick < 8; ++tick) {
                qtApp.processEvents();
                std::this_thread::sleep_for(std::chrono::milliseconds(40));
            }
            progDlg.grab().save(screenshotAllDir + "/progress_dialog.png", "PNG");
            if (auto* ptabs = progDlg.findChild<QTabWidget*>()) {
                if (ptabs->count() > 1) {
                    ptabs->setCurrentIndex(1);
                    qtApp.processEvents();
                    progDlg.grab().save(screenshotAllDir + "/progress_limiter.png", "PNG");
                }
                if (ptabs->count() > 2) {
                    ptabs->setCurrentIndex(2);
                    qtApp.processEvents();
                    progDlg.grab().save(screenshotAllDir + "/progress_completion.png", "PNG");
                }
            }
            progDlg.close();
            dope::DownloadManager::Instance().DeleteTask(task->GetId(), false);
        }

        mainWindow.ApplyTheme("paper");
        qtApp.processEvents();
        mainWindow.grab().save(screenshotAllDir + "/main_paper.png", "PNG");
        mainWindow.ApplyTheme("obsidian");
        std::cout << "Successfully saved QA screenshots to: " << screenshotAllDir.toStdString() << "\n";
        dope::DownloadManager::Instance().Shutdown();
        return 0;
    }

    if (!screenshotPath.isEmpty()) {
        qtApp.processEvents();
        if (dialogName == "AddUrl") {
            dope::ui::AddUrlDialog dlg(&mainWindow);
            dlg.show();
            qtApp.processEvents();
            QPixmap pix = dlg.grab();
            pix.save(screenshotPath, "PNG");
        } else if (dialogName == "AddTorrent") {
            dope::ui::AddTorrentDialog dlg(&mainWindow);
            dlg.show();
            qtApp.processEvents();
            QPixmap pix = dlg.grab();
            pix.save(screenshotPath, "PNG");
        } else if (dialogName == "Settings") {
            dope::ui::SettingsDialog dlg(&mainWindow);
            dlg.show();
            qtApp.processEvents();
            QPixmap pix = dlg.grab();
            pix.save(screenshotPath, "PNG");
        } else if (dialogName == "MediaSelection") {
            std::vector<dope::MediaStreamCandidate> streams = {
                {"https://manifest.googlevideo.com/api/manifest/hls_playlist/itag/137", "MP4 / AVC", "1080p60 FHD", 894324100, "Official_Trailer_1080p.mp4"},
                {"https://manifest.googlevideo.com/api/manifest/hls_playlist/itag/136", "MP4 / AVC", "720p60 HD", 452187300, "Official_Trailer_720p.mp4"},
                {"https://manifest.googlevideo.com/api/manifest/hls_playlist/itag/135", "MP4 / AVC", "480p SD", 215320000, "Official_Trailer_480p.mp4"},
                {"https://manifest.googlevideo.com/api/manifest/hls_playlist/itag/134", "MP4 / AVC", "360p", 112450000, "Official_Trailer_360p.mp4"},
                {"https://manifest.googlevideo.com/api/manifest/hls_playlist/itag/140", "M4A / AAC", "Audio (128 kbps)", 24150000, "Official_Trailer_Audio.m4a"}
            };
            dope::ui::MediaSelectionDialog dlg("Cyberpunk: Edgerunners — Official 4K Trailer", "https://youtube.com/watch?v=D6k8yq8rvno", streams, &mainWindow);
            dlg.show();
            qtApp.processEvents();
            QPixmap pix = dlg.grab();
            pix.save(screenshotPath, "PNG");
        } else if (dialogName == "DownloadProgress") {
            auto task = dope::DownloadManager::Instance().CreateTask(dope::Protocol::DirectHttp, "https://www.internetdownloadmanager.com/video2/idm.ogv", "C:/Downloads/DOPE/idm.ogv");
            task->SetFileName("idm.ogv");
            task->UpdateProgress(4360000, 17745000, 1916000, 6);
            dope::ui::DownloadProgressDialog dlg(task->GetId(), &mainWindow);
            dlg.show();
            qtApp.processEvents();
            QPixmap pix = dlg.grab();
            pix.save(screenshotPath, "PNG");
        } else {
            QPixmap pix = mainWindow.grab();
            pix.save(screenshotPath, "PNG");
        }
        std::cout << "Successfully saved native screenshot to: " << screenshotPath.toStdString() << "\n";
        dope::DownloadManager::Instance().Shutdown();
        return 0;
    }

    int ret = qtApp.exec();
    dope::DownloadManager::Instance().Shutdown();
#ifdef _WIN32
    if (hSingleInstanceMutex) {
        CloseHandle(hSingleInstanceMutex);
    }
#endif
    return ret;
}
