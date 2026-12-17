#include "event_logger.h"

#include <chrono>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>

EventLogger& EventLogger::instance() {
    static EventLogger inst;
    return inst;
}

EventLogger::EventLogger() = default;

std::string EventLogger::currentTimestamp() {
    auto now = std::chrono::system_clock::now();
    std::time_t t = std::chrono::system_clock::to_time_t(now);
    std::tm tmBuf {};
    localtime_r(&t, &tmBuf);
    std::ostringstream oss;
    oss << std::put_time(&tmBuf, "%Y-%m-%d %H:%M:%S");
    return oss.str();
}

void EventLogger::setLogFile(const std::string& path) {
    std::lock_guard<std::mutex> lock(mutex_);
    logFilePath_ = path;
}

void EventLogger::log(const std::string& category, const std::string& level, const std::string& message) {
    SystemEvent ev;
    std::vector<Listener> activeListeners;

    {
        std::lock_guard<std::mutex> lock(mutex_);
        ev.sequenceId = nextSeq_++;
        ev.timestamp = currentTimestamp();
        ev.category = category;
        ev.level = level;
        ev.message = message;

        events_.push_back(ev);
        if (events_.size() > 1000) {
            events_.erase(events_.begin(), events_.begin() + 200);
        }

        if (!logFilePath_.empty()) {
            std::ofstream out(logFilePath_, std::ios::app);
            if (out.is_open()) {
                out << "[" << ev.timestamp << "] [" << ev.level << "] [" << ev.category << "] "
                    << ev.message << "\n";
            }
        }

        for (const auto& pair : listeners_) {
            activeListeners.push_back(pair.second);
        }
    }

    for (const auto& cb : activeListeners) {
        if (cb) {
            cb(ev);
        }
    }
}

std::vector<SystemEvent> EventLogger::getEvents(size_t maxCount) const {
    std::lock_guard<std::mutex> lock(mutex_);
    if (events_.size() <= maxCount) {
        return events_;
    }
    return std::vector<SystemEvent>(events_.end() - static_cast<long>(maxCount), events_.end());
}

void EventLogger::clear() {
    std::lock_guard<std::mutex> lock(mutex_);
    events_.clear();
}

int EventLogger::addListener(Listener listener) {
    std::lock_guard<std::mutex> lock(mutex_);
    int id = nextListenerId_++;
    listeners_.emplace_back(id, std::move(listener));
    return id;
}

void EventLogger::removeListener(int listenerId) {
    std::lock_guard<std::mutex> lock(mutex_);
    for (auto it = listeners_.begin(); it != listeners_.end(); ++it) {
        if (it->first == listenerId) {
            listeners_.erase(it);
            break;
        }
    }
}
