#pragma once

#include <fstream>
#include <mutex>
#include <string>

namespace semi {

class Logger {
public:
    explicit Logger(const std::string& path);

    void info(const std::string& message) {
        log("INFO", message);
    }

    void warn(const std::string& message) {
        log("WARN", message);
    }

    void error(const std::string& message) {
        log("ERROR", message);
    }

private:
    void log(const char* level,
             const std::string& message);

    std::ofstream file_;
    std::mutex mutex_;
};

}