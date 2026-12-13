# 项目式学习路线

不要先逐行看完整个 main.cpp。先运行项目，再按照请求路径阅读和修改。

| 阶段 | 阅读入口 | 实战任务（自己动手） | 验收 |
|---|---|---|---|
| 1 | README、tools/client.py、scheduler.hpp | 下发任务、画状态转换图，新增一个机器人 | LIST 中多一个设备，原有测试相应更新 |
| 2 | scheduler.cpp 的 execute | 跟踪 SUBMIT；增加拒绝非法位置或晶圆编号的规则 | 合法请求通过，非法请求拒绝 |
| 3 | scheduler.cpp 的 worker | 画出主线程和 worker 的执行过程；尝试 1/2/4 个 worker，比较完成时间 | 能解释等待、notify、锁作用域 |
| 4 | main.cpp 的 Fd、Client | 用 GDB 观察连接的创建与释放，追踪 unique_ptr 所有权 | 反复连接断开，fd 数不持续增长 |
| 5 | main.cpp 的 read_client/write_client | 测试半包、粘包，设计长度前缀协议（可先另建分支） | 自动化测试覆盖碎片化请求和部分发送 |
| 6 | main.cpp 的 epoll 循环 | 画出 fd 注册、就绪事件、读写流程；理解 EPOLLOUT 动态注册 | 能解释阻塞/非阻塞、LT、Reactor |
| 7 | tests/integration.py | 新增并发竞争测试、超时测试；测量实际吞吐和延迟 | 保存测试结果，简历只填真实指标 |
| 8 | 全项目 | 加入独立机器人模拟客户端、心跳/断线、任务超时、故障恢复、持久日志 | 形成自己的 v2 版本 |

## 第一节：只追踪一条命令

在服务端使用较长的模拟耗时，如 `./build/semicontrol 9000 1 2 3000`。

1. 输入 `SUBMIT R1 W001 PORT1 CHAMBER1`。在 `Scheduler::execute` 找到 `queue_.push_back`，确认任务有哪些字段。
2. 紧接着输入 `STATUS R1`。观察 QUEUED/RUNNING，再等待状态变成 IDLE、结果 DONE。
3. 任务未完成时重复提交 R1，观察 `ERR DEVICE_UNAVAILABLE`。
4. 使用另一个终端连接客户端，向不同的机器人发送任务。观察一个工作线程为什么会产生排队。
5. 将工作线程数改为 2 再试；通过实际时间观察差别（无需宣称性能提升比例）。

思考：`r.state = State::Queued` 为什么在 `lock.unlock()` 前？如果先解锁再标记 QUEUED，另一个线程可能看到什么？如果 worker 持锁 sleep，STATUS 为什么会变慢？为什么 `cv_.wait` 使用谓词？为什么析构函数必须 join？

下一步自己添加 `HELP` 指令：在 `execute` 中加入处理分支、返回支持的命令，并在集成测试增加断言。这是第一个可记录到 Git 的个人修改。

## 推荐后续增强（未实现）

拆分协议解析与调度模块、设备接口抽象及独立 TCP 模拟设备、心跳与超时、告警历史与任务持久化、自动化压力测试、可选 SQLite/JSON 日志。每次只增加一个可验证的功能，不要为了技术名词强行引入 Redis、MQ、无锁结构或微服务。
