#ifndef EVENT_LOGGER_H
#define EVENT_LOGGER_H

#include <functional>
#include <mutex>
#include <string>
#include <vector>

struct SystemEvent {
    long long sequenceId;
    std::string timestamp;
    std::string category;
    std::string level;
    std::string message;
};

class EventLogger {
public:
    using Listener = std::function<void(const SystemEvent&)>;

    static EventLogger& instance();

    void log(const std::string& category, const std::string& level, const std::string& message);
    std::vector<SystemEvent> getEvents(size_t maxCount = 500) const;
    void clear();

    int addListener(Listener listener);
    void removeListener(int listenerId);

    void setLogFile(const std::string& path);

private:
    EventLogger();
    ~EventLogger() = default;
    EventLogger(const EventLogger&) = delete;
    EventLogger& operator=(const EventLogger&) = delete;

    static std::string currentTimestamp();

    mutable std::mutex mutex_;
    std::vector<SystemEvent> events_;
    std::vector<std::pair<int, Listener>> listeners_;
    long long nextSeq_ = 1;
    int nextListenerId_ = 1;
    std::string logFilePath_ = "data/system.log";
};

#endif
