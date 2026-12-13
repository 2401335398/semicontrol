# SemiControl v1.0 — 半导体机器人设备通信与并发任务调度系统（个人仿真项目）

基于 C++17 / Linux 的本地 TCP 服务端，模拟上位机向 8 个逻辑机器人下发晶圆搬运任务。网络连接属于上位机客户端；机器人是服务端内存中的仿真对象，并非真实设备接入。项目不连接真实硬件、不实现安全联锁或行业标准协议，不适用于实际设备控制。

## 1. 快速运行

在 Ubuntu 或 WSL2 Ubuntu 中安装工具：

```bash
sudo apt update
sudo apt install build-essential cmake python3
```

进入解压后的 `SemiControl` 目录：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Debug
cmake --build build -j2
ctest --test-dir build --output-on-failure
./build/semicontrol 9000 2 4 2000
```

参数依次为端口、工作线程数、等待队列容量、每个模拟任务耗时（毫秒）。默认值 9000、2、4、500。端口 0 由操作系统分配。服务只监听 127.0.0.1，避免将无认证的演示协议开放到外部网络。

另开一个终端进入相同目录：

```bash
python3 tools/client.py 9000
```

依次输入（每行回车）：

```text
PING
LIST
SUBMIT R1 W001 PORT1 CHAMBER1
STATUS R1
SUBMIT R2 W002 PORT2 CHAMBER2
STATUS R2
STATS
FAULT R3
SUBMIT R3 W003 PORT1 CHAMBER1
RESET R3
STATUS R3
quit
```

`SUBMIT` 返回 `OK TASK 1` 等受理编号，不代表完成；`STATUS` 返回如 `OK R1:RUNNING:1:PENDING`，完成后变为 `OK R1:IDLE:1:DONE`。如果手动输入比较慢，可能直接观察到完成状态。`FAULT` 只允许对空闲设备注入故障。服务端 Ctrl+C 后停止接收新命令，并等待已受理任务执行结束，再关闭进程（现有客户端连接先关闭）。

## 2. 架构

```mermaid
flowchart TD
  A[Python 上位机客户端] -->|TCP 文本协议| B[epoll 非阻塞事件循环]
  B --> C[Scheduler 指令处理]
  C --> D[机器人状态表 map]
  C --> E[有界任务队列 deque]
  E --> F[工作线程池]
  F -->|状态回写| D
  D -->|STATUS/LIST| C
  C -->|响应| B
```

网络线程负责收发、拆包和快速指令处理。工作线程通过 condition_variable 等待任务，在释放 mutex 后模拟耗时操作。设备状态和队列由同一把锁保护，检查空闲、检查队列容量、入队、标记 QUEUED 构成一个不可被其他线程观察到中间状态的临界区。不同设备可并行，单台设备不允许重复占用。

## 3. 代码导航

| 文件 | 职责 | 重点 |
|---|---|---|
| include/scheduler.hpp | 数据模型、类接口 | enum class、struct、容器、对象所有权 |
| src/scheduler.cpp | 状态转换、任务受理、工作线程、关闭 | mutex、unique_lock、condition_variable、move、join |
| src/main.cpp | TCP 服务、连接管理、消息边界 | fd RAII、unique_ptr、epoll、非阻塞 I/O、部分发送 |
| tools/client.py | 交互式演示客户端 | Python socket |
| tests/integration.py | 启动真实服务并验证协议 | 集成测试、边界条件 |
| CMakeLists.txt | 编译、链接、CTest | 工程构建 |
| docs/learning.md | 学习路线与练习 | 按功能阅读，不按语法顺序 |

## 4. 协议

UTF-8/ASCII 文本，一行一个请求，LF 分隔（CRLF 也可）；参数以空白分隔，不能含空格。每个完整请求返回一行，`OK` 或 `ERR` 开头。TCP 是字节流，不保证一次 recv 对应一次请求。服务端保存每个连接的输入/输出缓冲，处理半包、多条指令同包、非阻塞部分写。单行最大 4096 字节、用户态待发送缓冲上限 65536 字节、最多 64 个客户端连接；超限关闭连接。任务队列容量仅指等待执行的任务数，不含正在执行的任务。

| 命令 | 含义 |
|---|---|
| PING | 连通性检查 |
| LIST | 列出 8 个逻辑设备 |
| STATUS R1 | 设备状态、最近受理任务编号及结果 |
| SUBMIT R1 W001 PORT1 CHAMBER1 | 请求搬运指定晶圆，从起点到终点 |
| FAULT R1 | 空闲设备故障注入 |
| RESET R1 | 清除模拟故障 |
| STATS | 等待数、完成数、因繁忙/队列满/关闭而拒绝的请求数 |

设备状态：IDLE → QUEUED → RUNNING → IDLE；IDLE → FAULT → IDLE。任务结果只有 NONE/PENDING/DONE；故障不在运行途中注入。晶圆编号与位置保存在任务数据中，目前不维护库存和物理位置约束。

## 5. 验证与限制

`ctest` 运行 Python 集成测试，覆盖 TCP 命令边界、多个客户端、设备互斥、队列满、故障注入/复位、无效请求、任务完成、统计、过长指令和进程退出。测试是功能验证，并非负载或安全认证。没有测量 QPS 或 P99，不能在简历声称未经测量的性能。只保存每台设备的最近任务，重启状态丢失；尚未实现独立设备通信连接、任务超时、运行中故障、重试、日志持久化、认证加密、真实 SECS/GEM 或 EtherCAT 等。关闭时不保证待发送的响应交付；无真实设备安全控制能力。

## 6. 简历参考（完成理解、修改、验证后按实际贡献调整）

**SemiControl | 基于 C++17/Linux 的半导体机器人设备通信与并发任务调度仿真系统 | 个人项目**

- 使用 Linux TCP Socket 与 epoll 构建非阻塞事件循环，实现多客户端接入、基于换行符的消息拆分及部分发送处理。
- 基于固定工作线程、mutex、condition_variable 与有界任务队列实现异步任务调度，支持设备级任务互斥、忙碌拒绝与队列容量控制。
- 设计机器人状态机及状态查询、故障注入与复位命令，利用 RAII 管理文件描述符和线程生命周期，退出时排空已受理任务。
- 使用 CMake 构建工程，并通过 Python Socket 与 CTest 编写/运行集成测试，覆盖正常流程及异常边界。

源码为 AI 提供的学习起点，不应把未实际完成的修改、测试或设计工作写成个人贡献。建议在 Git 仓库中记录自己逐步理解和修改的 commit，并写下自己的设计取舍和测试结果。
