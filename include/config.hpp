#pragma once

#include <string>

namespace semi {

// 保存服务端的所有配置参数
struct Config {
    int port = 9000;
    int robots = 8;
    int workers = 2;
    int queue_capacity = 4;
    int delay_ms = 500;
};

// 读取配置文件，并返回配置对象
Config load_config(const std::string& path);

}