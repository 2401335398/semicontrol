#include "logger.hpp"
#include <ctime>
#include <iomanip>
#include <iostream>
#include <stdexcept>

namespace semi {

// 构造函数：以追加模式打开文件
Logger::Logger(const std::string& path)
    : file_(path, std::ios::app) {

    if (!file_) {
        throw std::runtime_error(
            "cannot open log: " + path
        );
    }
}

// 统一的日志写入函数
void Logger::log(const char* level,
                 const std::string& message) {

    // 保护共享的文件流
    std::lock_guard<std::mutex> lock(mutex_);

    // 获取当前时间
    const auto now = std::time(nullptr);

    std::tm tm{};

    if (::localtime_r(&now, &tm)) {
        file_ << std::put_time(
            &tm, "%Y-%m-%d %H:%M:%S"
        );
    } else {
        file_ << "UNKNOWN_TIME";
    }

    // 写入日志等级和内容
    file_ << " [" << level << "] "
          << message << std::endl;

    // 检查写入是否失败
    if (!file_) {
        std::cerr << "ERROR: log write failed\n";
    }
}

}