#include "Application.hpp"
#include "DownloadManager.hpp"
#include "common/Logger.hpp"
#include "common/Config.hpp"
#include "common/Version.hpp"
#include <iostream>
#include <filesystem>
#include <csignal>
#include <thread>

#ifdef _WIN32
#include <windows.h>
#include <shlobj.h>
#endif

namespace dope {

namespace {
void SignalHandler(int signum) {
    DOPE_LOG_INFO("Application", "Signal received: " + std::to_string(signum) + ". Triggering clean shutdown.");
    Application::Instance().RequestShutdown();
}

#ifdef _WIN32
BOOL WINAPI ConsoleCtrlHandler(DWORD ctrlType) {
    switch (ctrlType) {
        case CTRL_C_EVENT:
        case CTRL_BREAK_EVENT:
        case CTRL_CLOSE_EVENT:
        case CTRL_SHUTDOWN_EVENT:
            DOPE_LOG_INFO("Application", "Windows console close/shutdown event received.");
            Application::Instance().RequestShutdown();
            return TRUE;
    }
    return FALSE;
}
#endif
}

Application::Application() = default;

Application::~Application() {
    RequestShutdown();
}

void Application::SetupDirectories() {
#ifdef _WIN32
    char appData[MAX_PATH];
    if (SUCCEEDED(SHGetFolderPathA(NULL, CSIDL_APPDATA, NULL, 0, appData))) {
        dataDir_ = std::string(appData) + "\\DOPE";
    } else {
        dataDir_ = ".\\dope_data";
    }
#else
    const char* home = getenv("HOME");
    dataDir_ = home ? (std::string(home) + "/.dope") : "./dope_data";
#endif

    std::filesystem::create_directories(dataDir_);
    std::filesystem::create_directories(dataDir_ + "/logs");
    std::filesystem::create_directories(dataDir_ + "/downloads");
}

void Application::RegisterSignalHandlers() {
    std::signal(SIGINT, SignalHandler);
    std::signal(SIGTERM, SignalHandler);

#ifdef _WIN32
    SetConsoleCtrlHandler(ConsoleCtrlHandler, TRUE);
#endif
}

bool Application::Initialize(int argc, char* argv[]) {
    std::string customDb;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if (arg == "--data-dir" && i + 1 < argc) {
            dataDir_ = argv[++i];
        } else if (arg == "--db" && i + 1 < argc) {
            customDb = argv[++i];
        }
    }

    if (dataDir_.empty()) {
        SetupDirectories();
    } else {
        std::filesystem::create_directories(dataDir_);
        std::filesystem::create_directories(dataDir_ + "/logs");
        std::filesystem::create_directories(dataDir_ + "/downloads");
    }

    RegisterSignalHandlers();

    std::string logPath = dataDir_ + "/logs/dope.log";
    Logger::Instance().Init(logPath);

    DOPE_LOG_INFO("Application", "==================================================");
    DOPE_LOG_INFO("Application", std::string("  DOPE Download Manager ") + DOPE_VERSION_TAG);
    DOPE_LOG_INFO("Application", "  Platform: Windows 10/11 x86_64                  ");
    DOPE_LOG_INFO("Application", "==================================================");
    DOPE_LOG_INFO("Application", "Data Directory: " + dataDir_);

    std::string dbPath = customDb.empty() ? (dataDir_ + "/dope_state.db") : customDb;
    if (!DownloadManager::Instance().Initialize(dbPath)) {
        DOPE_LOG_FATAL("Application", "Failed to initialize DownloadManager database at: " + dbPath);
        return false;
    }

    isRunning_.store(true);
    return true;
}

int Application::Run() {
    DOPE_LOG_INFO("Application", "Engine event loop running. Ready for tasks.");
    
    // In headless or native mode without Qt event loop, keep alive or run maintenance
    while (isRunning_.load()) {
        std::this_thread::sleep_for(std::chrono::milliseconds(50));
    }

    DOPE_LOG_INFO("Application", "Shutting down application cleanly.");
    DownloadManager::Instance().Shutdown();
    Logger::Instance().Shutdown();
    return 0;
}

void Application::RequestShutdown() {
    isRunning_.store(false);
}

} // namespace dope
