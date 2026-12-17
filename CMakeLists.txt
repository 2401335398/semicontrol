cmake_minimum_required(VERSION 3.16)
project(SemiControl LANGUAGES CXX)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
find_package(Threads REQUIRED)
add_library(scheduler
    src/scheduler.cpp
    src/logger.cpp
)
target_include_directories(scheduler PUBLIC include)
target_link_libraries(scheduler PUBLIC Threads::Threads)
target_compile_options(scheduler PRIVATE -Wall -Wextra -Wpedantic)

add_executable(semicontrol
    src/main.cpp
    src/config.cpp
)

target_link_libraries(semicontrol PRIVATE scheduler)
# 第25课：添加模拟设备控制器
target_sources(
    scheduler
    PRIVATE
    src/device_controller.cpp
)
target_compile_options(semicontrol PRIVATE -Wall -Wextra -Wpedantic)
include(CTest)
if(BUILD_TESTING)
  find_package(Python3 REQUIRED COMPONENTS Interpreter)
  add_test(NAME integration COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.py $<TARGET_FILE:semicontrol>)
  set_tests_properties(integration PROPERTIES TIMEOUT 20)
endif()
