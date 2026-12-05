#pragma once

#include <string>
#include <fstream>
#include <mutex>
#include <iostream>
#include <sstream>
#include <chrono>
#include <iomanip>

namespace dope {

enum class LogLevel {
    Trace,
    Debug,
    Info,
    Warning,
    Error,
    Fatal
};

class Logger {
public:
    static Logger& Instance() {
        static Logger instance;
        return instance;
    }

    void Init(const std::string& logFilePath = "") {
        std::lock_guard<std::mutex> lock(mtx_);
        if (!logFilePath.empty()) {
            fileStream_.open(logFilePath, std::ios::out | std::ios::app);
        }
    }

    void Log(LogLevel level, const std::string& tag, const std::string& message) {
        std::lock_guard<std::mutex> lock(mtx_);
        auto now = std::chrono::system_clock::now();
        auto in_time_t = std::chrono::system_clock::to_time_t(now);
        auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(now.time_since_epoch()) % 1000;

        std::stringstream ss;
        ss << std::put_time(std::localtime(&in_time_t), "%Y-%m-%d %H:%M:%S");
        ss << '.' << std::setfill('0') << std::setw(3) << ms.count();

        std::string levelStr = LevelToString(level);
        std::string line = "[" + ss.str() + "] [" + levelStr + "] [" + tag + "] " + message + "\n";

        // Console output
        if (level >= LogLevel::Warning) {
            std::cerr << line;
        } else {
            std::cout << line;
        }

        // File output
        if (fileStream_.is_open()) {
            fileStream_ << line << std::flush;
        }
    }

    void Shutdown() {
        std::lock_guard<std::mutex> lock(mtx_);
        if (fileStream_.is_open()) {
            fileStream_.close();
        }
    }

private:
    Logger() = default;
    ~Logger() { Shutdown(); }
    Logger(const Logger&) = delete;
    Logger& operator=(const Logger&) = delete;

    static std::string LevelToString(LogLevel level) {
        switch (level) {
            case LogLevel::Trace:   return "TRACE";
            case LogLevel::Debug:   return "DEBUG";
            case LogLevel::Info:    return "INFO ";
            case LogLevel::Warning: return "WARN ";
            case LogLevel::Error:   return "ERROR";
            case LogLevel::Fatal:   return "FATAL";
        }
        return "UNKNOWN";
    }

    std::mutex mtx_;
    std::ofstream fileStream_;
};

#define DOPE_LOG_TRACE(tag, msg) dope::Logger::Instance().Log(dope::LogLevel::Trace, tag, msg)
#define DOPE_LOG_DEBUG(tag, msg) dope::Logger::Instance().Log(dope::LogLevel::Debug, tag, msg)
#define DOPE_LOG_INFO(tag, msg)  dope::Logger::Instance().Log(dope::LogLevel::Info, tag, msg)
#define DOPE_LOG_WARN(tag, msg)  dope::Logger::Instance().Log(dope::LogLevel::Warning, tag, msg)
#define DOPE_LOG_ERROR(tag, msg) dope::Logger::Instance().Log(dope::LogLevel::Error, tag, msg)
#define DOPE_LOG_FATAL(tag, msg) dope::Logger::Instance().Log(dope::LogLevel::Fatal, tag, msg)

} // namespace dope
