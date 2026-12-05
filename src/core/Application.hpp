#pragma once

#include <string>
#include <atomic>

namespace dope {

class Application {
public:
    static Application& Instance() {
        static Application instance;
        return instance;
    }

    bool Initialize(int argc, char* argv[]);
    int Run();
    void RequestShutdown();
    bool IsRunning() const { return isRunning_.load(); }

    const std::string& GetDataDirectory() const { return dataDir_; }

private:
    Application();
    ~Application();
    Application(const Application&) = delete;
    Application& operator=(const Application&) = delete;

    void SetupDirectories();
    void RegisterSignalHandlers();

    std::atomic<bool> isRunning_{false};
    std::string dataDir_;
};

} // namespace dope
