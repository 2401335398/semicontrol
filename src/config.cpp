#include "config.hpp"
#include <fstream>
#include <set>
#include <stdexcept>

namespace {

// 去除字符串首尾的空白字符
std::string trim(const std::string& s) {
    auto first = s.find_first_not_of(" \t\r\n");

    if (first == std::string::npos)
        return "";

    auto last = s.find_last_not_of(" \t\r\n");

    return s.substr(first, last - first + 1);
}

// 将字符串转换为整数，并检查范围
int parse_int(const std::string& value,
              int min, int max) {

    std::size_t end = 0;

    int n = std::stoi(value, &end);

    if (end != value.size() || n < min || n > max)
        throw std::invalid_argument(
            "invalid value: " + value
        );

    return n;
}

}

namespace semi {

Config load_config(const std::string& path) {

    std::ifstream file(path);

    if (!file)
        throw std::runtime_error(
            "cannot open config: " + path
        );

    Config cfg;

    // 记录已经出现过的配置项
    std::set<std::string> seen;

    std::string line;

    while (std::getline(file, line)) {

        line = trim(line);

        // 跳过空行和注释
        if (line.empty() || line[0] == '#')
            continue;

        // 查找等号
        auto pos = line.find('=');

        if (pos == std::string::npos)
            throw std::runtime_error(
                "expected key=value: " + line
            );

        // 拆分配置名称和配置值
        auto key = trim(line.substr(0, pos));

        auto value = trim(line.substr(pos + 1));

        // 拒绝重复的配置项
        if (!seen.insert(key).second)
            throw std::runtime_error(
                "duplicate key: " + key
            );

        // 修改对应的配置成员
        if (key == "port")
            cfg.port = parse_int(value, 0, 65535);

        else if (key == "robots")
            cfg.robots = parse_int(value, 1, 64);

        else if (key == "workers")
            cfg.workers = parse_int(value, 1, 16);

        else if (key == "queue_capacity")
            cfg.queue_capacity = parse_int(value, 1, 64);

        else if (key == "delay_ms")
            cfg.delay_ms = parse_int(value, 0, 10000);

        else
            throw std::runtime_error(
                "unknown key: " + key
            );
    }

    // 确认文件是正常读取结束的
    if (file.bad() || !file.eof())
        throw std::runtime_error(
            "cannot read config: " + path
        );

    return cfg;
}

}