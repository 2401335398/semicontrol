
cmake_minimum_required(VERSION 3.16)

project(SemiControl LANGUAGES CXX)

# ==================== C++标准 ====================

set(CMAKE_CXX_STANDARD 17)

set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(CMAKE_CXX_EXTENSIONS OFF)

find_package(Threads REQUIRED)

# ==================== 原有Scheduler库 ====================

add_library(scheduler

    src/scheduler.cpp
    src/task_history.cpp

    src/logger.cpp
)

target_include_directories(
    scheduler PUBLIC include
)

target_link_libraries(
    scheduler PUBLIC Threads::Threads
)

target_compile_options(
    scheduler PRIVATE
    -Wall -Wextra -Wpedantic
)

# ==================== 原有TCP服务器 ====================

add_executable(semicontrol

    src/main.cpp

    src/config.cpp
)

target_link_libraries(
    semicontrol PRIVATE scheduler
)

target_compile_options(
    semicontrol PRIVATE
    -Wall -Wextra -Wpedantic
)

# ==================== 第26C课：Modbus库 ====================

add_library(modbus

    src/modbus.cpp
)

target_include_directories(
    modbus PUBLIC include
)

target_compile_options(
    modbus PRIVATE
    -Wall -Wextra -Wpedantic
)

# ==================== 第26D课：串口库 ====================

add_library(serial_port

    src/serial_port.cpp
)

target_include_directories(
    serial_port PUBLIC include
)

target_compile_options(
    serial_port PRIVATE
    -Wall -Wextra -Wpedantic
)

# ==================== 第26E课：设备演示程序 ====================

add_executable(robot_demo

    tools/robot_demo.cpp
)

target_link_libraries(
    robot_demo PRIVATE
    modbus
    serial_port
    Threads::Threads
)

target_compile_options(
    robot_demo PRIVATE
    -Wall -Wextra -Wpedantic
)

# ==================== 自动化测试 ====================

include(CTest)

if(BUILD_TESTING)

    find_package(
        Python3 REQUIRED
        COMPONENTS Interpreter
    )

    # 原有TCP服务器集成测试
    add_test(
        NAME integration

        COMMAND
        ${Python3_EXECUTABLE}
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/integration.py
        $<TARGET_FILE:semicontrol>
    )

    set_tests_properties(
        integration PROPERTIES TIMEOUT 20
    )

    # 第31课：虚拟串口 + TCP 端到端对账测试
    add_test(
        NAME reconciliation
        COMMAND ${Python3_EXECUTABLE} -B
                ${CMAKE_CURRENT_SOURCE_DIR}/tests/reconciliation.py
                $<TARGET_FILE:semicontrol>
    )
    set_tests_properties(reconciliation PROPERTIES TIMEOUT 30)

    add_test(NAME lifecycle COMMAND ${Python3_EXECUTABLE} -B
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/lifecycle.py $<TARGET_FILE:semicontrol>)
    set_tests_properties(lifecycle PROPERTIES TIMEOUT 45)
    set_tests_properties(integration PROPERTIES
        ENVIRONMENT "SEMICONTROL_R1_PORT=;SEMICONTROL_INTERLOCK=0")

    # Modbus协议测试程序
    add_executable(
        modbus_test
        tests/modbus_test.cpp
    )

    target_link_libraries(
        modbus_test PRIVATE modbus
    )

    add_test(
        NAME modbus_test
        COMMAND modbus_test
    )

    # Python虚拟机械臂单元测试
    add_test(
        NAME robot_test

        COMMAND
        ${Python3_EXECUTABLE}
        -B
        ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_robot.py
    )

endif()


# ==================== 第27课：设备控制器 ====================

add_library(device_controller
    src/device_controller.cpp
)

target_include_directories(
    device_controller PUBLIC include
)

target_link_libraries(
    device_controller PUBLIC
    modbus
    serial_port
    Threads::Threads
)

target_compile_options(
    device_controller PRIVATE
    -Wall -Wextra -Wpedantic
)

# 让原有robot_demo使用新的设备控制器
target_link_libraries(
    robot_demo PRIVATE
    device_controller
)

# ==================== 设备控制集成测试 ====================

if(BUILD_TESTING)

    foreach(mode normal fault slow)

        add_test(
            NAME device_controller_${mode}

            COMMAND
            ${Python3_EXECUTABLE}
            -B
            ${CMAKE_CURRENT_SOURCE_DIR}/tools/sim.py
            ${mode} $<TARGET_FILE:robot_demo>
        )

        set_tests_properties(
            device_controller_${mode}
            PROPERTIES TIMEOUT 12
        )

    endforeach()

endif()

# 第28课：Scheduler接入设备控制模块
target_link_libraries(
    scheduler PUBLIC
    device_controller
)
