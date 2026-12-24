#include "task_history.hpp"

#include <charconv>
#include <sstream>

namespace semi {
namespace {
using namespace std::chrono;

std::int64_t wall_ms() {
    return duration_cast<milliseconds>(system_clock::now().time_since_epoch()).count();
}

bool positive(const std::string& text, std::uint64_t& value) {
    const auto* end = text.data() + text.size();
    auto parsed = std::from_chars(text.data(), end, value);
    return parsed.ec == std::errc{} && parsed.ptr == end && value != 0;
}

std::string show(std::int64_t value) {
    return value < 0 ? "-" : std::to_string(value);
}
} // namespace

void TaskHistory::accept(std::uint64_t id, const std::string& robot,
                         const std::string& wafer, const std::string& from,
                         const std::string& to) {
    TaskRecord r{robot, wafer, from, to};
    r.accepted_ms = wall_ms();
    r.accepted = Clock::now();
    records_.emplace(id, std::move(r));
}

void TaskHistory::start(std::uint64_t id) {
    auto& r = records_.at(id);
    r.status = "RUNNING";
    r.started_ms = wall_ms();
    r.started = Clock::now();
    r.wait_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        r.started - r.accepted).count();
}

void TaskHistory::finish(std::uint64_t id, const std::string& outcome,
                         const std::string& detail) {
    auto& r = records_.at(id);
    r.finished_ms = wall_ms();
    r.run_ms = std::chrono::duration_cast<std::chrono::milliseconds>(
        Clock::now() - r.started).count();
    r.status = outcome;
    if (!detail.empty()) {
        // 保持单行协议，错误文本不能注入额外的键值对。
        r.reason = detail.substr(0, 160);
        for (char& ch : r.reason) {
            if (static_cast<unsigned char>(ch) <= 32 || ch == '=') ch = '_';
        }
    }
    finished_.push_back(id);
    if (finished_.size() > MaxFinished) {
        records_.erase(finished_.front());
        finished_.pop_front();
    }
}

std::string TaskHistory::query(const std::vector<std::string>& args) const {
    std::ostringstream out;
    if (args[0] == "TASKS") {
        if (args.size() > 2) return "ERR SYNTAX";
        std::uint64_t count = 10;
        if (args.size() == 2 && (!positive(args[1], count) || count > MaxFinished))
            return "ERR INVALID_LIMIT";
        out << "OK TASKS";
        for (auto it = records_.rbegin(); it != records_.rend() && count; ++it, --count)
            out << ' ' << it->first << ':' << it->second.robot << ':' << it->second.status;
        return out.str();
    }
    if (args.size() != 2) return "ERR SYNTAX";
    std::uint64_t id = 0;
    if (!positive(args[1], id)) return "ERR INVALID_ID";
    auto it = records_.find(id);
    if (it == records_.end()) return "ERR NO_TASK";
    const auto& r = it->second;
    out << "OK TASK " << id << ' ' << r.status
        << " robot=" << r.robot << " wafer=" << r.wafer
        << " from=" << r.from << " to=" << r.to
        << " accepted_ms=" << r.accepted_ms
        << " started_ms=" << show(r.started_ms) << " finished_ms=" << show(r.finished_ms)
        << " wait_ms=" << show(r.wait_ms) << " run_ms=" << show(r.run_ms)
        << " reason=" << r.reason;
    return out.str();
}
} // namespace semi
