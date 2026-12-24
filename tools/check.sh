#!/usr/bin/env bash
# 无需 CMake 的等价检查入口。独立构建目录避免混用插桩版本。
set -euo pipefail
cd "$(dirname "$0")/.."
mode=${1:-release}
flags=(-std=c++17 -pthread -Iinclude -Wall -Wextra -Wpedantic)
case "$mode" in
  release) flags+=(-O2) ;;
  asan) flags+=(-g -O1 -no-pie -fno-omit-frame-pointer -fsanitize=address,undefined -fno-sanitize-recover=all) ;;
  tsan) flags+=(-g -O1 -no-pie -fno-omit-frame-pointer -fsanitize=thread) ;;
  *) echo 'usage: bash tools/check.sh [release|asan|tsan]' >&2; exit 2 ;;
esac
out=build/check-$mode
mkdir -p "$out"
cxx=${CXX:-g++}
common=(src/modbus.cpp src/serial_port.cpp src/device_controller.cpp)
"$cxx" "${flags[@]}" src/*.cpp -o "$out/semicontrol"
"$cxx" "${flags[@]}" "${common[@]}" tools/robot_demo.cpp -o "$out/robot_demo"
"$cxx" "${flags[@]}" src/modbus.cpp tests/modbus_test.cpp -o "$out/modbus_test"
unset SEMICONTROL_R1_PORT SEMICONTROL_INTERLOCK PYTHONOPTIMIZE
"$out/modbus_test"
python3 -B tests/test_robot.py
for test in normal fault slow; do
    python3 -B tools/sim.py "$test" "$out/robot_demo"
done
for test in integration reconciliation lifecycle; do
    python3 -B "tests/$test.py" "$out/semicontrol"
done
echo "PASS $mode"
