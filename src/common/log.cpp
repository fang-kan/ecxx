#include "common/log.h"

#include <iostream>
#include <ostream>

namespace ecxx::common {

std::string_view log_level_name(LogLevel level) {
    switch (level) {
        case LogLevel::kDebug: return "debug";
        case LogLevel::kInfo: return "info";
        case LogLevel::kWarn: return "warn";
        case LogLevel::kError: return "error";
    }
    return "unknown";
}

Logger::Logger() : sink_(&std::cerr), min_level_(LogLevel::kInfo) {}

Logger::Logger(std::ostream& sink, LogLevel min_level)
    : sink_(&sink), min_level_(min_level) {}

void Logger::log(LogLevel level, std::string_view message) {
    if (sink_ == nullptr) return;
    if (static_cast<int>(level) < static_cast<int>(min_level_)) return;
    *sink_ << '[' << log_level_name(level) << "] " << message << '\n';
    if (level == LogLevel::kWarn || level == LogLevel::kError) sink_->flush();
}

}  // namespace ecxx::common
