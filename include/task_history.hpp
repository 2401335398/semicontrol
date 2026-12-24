#pragma once

#include <chrono>
#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <vector>

namespace semi {

// 第32课。所有操作由 Scheduler::mutex_ 串行化，不再引入第二把锁。
class TaskHistory {
public:
    void accept(std::uint64_t id, const std::string& robot, const std::string& wafer,
                const std::string& from, const std::string& to);
    void start(std::uint64_t id);
    void finish(std::uint64_t id, const std::string& outcome, const std::string& detail);
    std::string query(const std::vector<std::string>& args) const;

private:
    using Clock = std::chrono::steady_clock;
    struct TaskRecord {
        std::string robot, wafer, from, to;
        std::string status = "QUEUED";
        std::string reason = "-";
        std::int64_t accepted_ms = 0, started_ms = -1, finished_ms = -1;
        std::int64_t wait_ms = -1, run_ms = -1;
        Clock::time_point accepted{}, started{};
    };

    // 按完成顺序淘汰。先受理的慢任务可能后结束，不能按最小 id 淘汰。
    static constexpr std::size_t MaxFinished = 100;
    std::map<std::uint64_t, TaskRecord> records_;
    std::deque<std::uint64_t> finished_;
};

} // namespace semi
