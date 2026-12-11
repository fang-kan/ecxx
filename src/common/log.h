// ecxx — 简单日志（默认写 stderr；无全局可变状态）
#pragma once

#include <iosfwd>
#include <string_view>

namespace ecxx::common {

enum class LogLevel {
    kDebug = 0,
    kInfo = 1,
    kWarn = 2,
    kError = 3,
};

std::string_view log_level_name(LogLevel level);

class Logger {
public:
    // 写 std::cerr，最低级别 kInfo。
    Logger();
    explicit Logger(std::ostream& sink, LogLevel min_level = LogLevel::kInfo);

    void set_min_level(LogLevel level) { min_level_ = level; }
    LogLevel min_level() const { return min_level_; }

    void log(LogLevel level, std::string_view message);
    void debug(std::string_view message) { log(LogLevel::kDebug, message); }
    void info(std::string_view message) { log(LogLevel::kInfo, message); }
    void warn(std::string_view message) { log(LogLevel::kWarn, message); }
    void error(std::string_view message) { log(LogLevel::kError, message); }

private:
    std::ostream* sink_ = nullptr;
    LogLevel min_level_ = LogLevel::kInfo;
};

}  // namespace ecxx::common
