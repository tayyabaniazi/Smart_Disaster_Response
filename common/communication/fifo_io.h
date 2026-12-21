#ifndef FIFO_IO_H
#define FIFO_IO_H

// Small POSIX helpers for line-based named FIFOs, shared by the modules.
#include <cerrno>
#include <cstring>
#include <fcntl.h>
#include <poll.h>
#include <string>
#include <sys/stat.h>
#include <unistd.h>
#include <vector>

// Create the FIFO with mkfifo() if it does not exist yet.
inline bool ensureNamedFifo(const std::string& path, std::string& errorOut) {
    struct stat st {};
    if (::lstat(path.c_str(), &st) == 0) {
        if (S_ISFIFO(st.st_mode)) return true;
        errorOut = "Path exists and is not a FIFO: " + path;
        return false;
    }
    if (::mkfifo(path.c_str(), 0666) == -1 && errno != EEXIST) {
        errorOut = "mkfifo(" + path + ") failed: " + std::strerror(errno);
        return false;
    }
    return true;
}

// Write one whole line. O_NONBLOCK makes open() fail with ENXIO instead of
// blocking forever when nobody has the FIFO open for reading. With
// createIfMissing=false a missing FIFO means "the reader is not running".
inline bool writeFifoLine(const std::string& path, const std::string& line, std::string& errorOut,
                          bool createIfMissing = true) {
    if (createIfMissing && !ensureNamedFifo(path, errorOut)) return false;
    int fd = ::open(path.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
    if (fd == -1) {
        errorOut = errno == ENXIO    ? "no reader on " + path
                   : errno == ENOENT ? path + " does not exist (reader not running)"
                                     : "open(" + path + ") failed: " + std::strerror(errno);
        return false;
    }
    size_t done = 0;
    while (done < line.size()) {
        ssize_t n = ::write(fd, line.data() + done, line.size() - done);
        if (n < 0 && errno == EINTR) continue;
        if (n < 0) {
            errorOut = "write(" + path + ") failed: " + std::strerror(errno);
            ::close(fd);
            return false;
        }
        done += static_cast<size_t>(n);
    }
    ::close(fd);
    return true;
}

// Read what is available from fd and append complete lines to `lines`.
// Returns >0 bytes read, 0 at EOF (every writer closed), -1 on error or
// when nothing is ready (errno EAGAIN). Partial lines stay in `buffer`.
inline ssize_t readFifoLines(int fd, std::string& buffer, std::vector<std::string>& lines) {
    char chunk[512];
    ssize_t n = ::read(fd, chunk, sizeof chunk);
    if (n <= 0) return n;
    buffer.append(chunk, static_cast<size_t>(n));
    size_t nl;
    while ((nl = buffer.find('\n')) != std::string::npos) {
        if (nl > 0) lines.push_back(buffer.substr(0, nl));
        buffer.erase(0, nl + 1);
    }
    return n;
}

// Reads lines from a named FIFO that many short-lived writers open, write one
// line and close.
//
// A FIFO reports end-of-file when its last writer closes. A reader that then
// closes and reopens has a gap in which writers get ENXIO and the message is
// lost. So this reader also opens its own write end and keeps it open: the
// FIFO always has a writer, never reports EOF, and no message is lost.
// If the FIFO is removed or replaced (the other process restarted), it
// reopens the new one.
class FifoLineReader {
  public:
    FifoLineReader() = default;
    FifoLineReader(const FifoLineReader&) = delete;
    FifoLineReader& operator=(const FifoLineReader&) = delete;
    ~FifoLineReader() { close(); }

    // create=true: make the FIFO if missing (this side owns it).
    // create=false: wait until the other side has made it.
    void setPath(const std::string& path, bool create) {
        close();
        path_ = path;
        create_ = create;
    }

    // Waits up to timeoutMs and appends complete lines. Returns false when
    // nothing was read.
    bool poll(int timeoutMs, std::vector<std::string>& lines) {
        if (!sameFifo()) close();
        if (readFd_ == -1 && !open()) {
            ::usleep(static_cast<useconds_t>(timeoutMs) * 1000);
            return false;
        }
        pollfd pfd{readFd_, POLLIN, 0};
        if (::poll(&pfd, 1, timeoutMs) <= 0) return false;
        size_t before = lines.size();
        while (readFifoLines(readFd_, buffer_, lines) > 0) {}
        return lines.size() > before;
    }

    void close() {
        if (readFd_ != -1) ::close(readFd_);
        if (keepFd_ != -1) ::close(keepFd_);
        readFd_ = keepFd_ = -1;
        buffer_.clear();
    }

    bool isOpen() const { return readFd_ != -1; }
    const std::string& path() const { return path_; }

    // Open now instead of on the first poll(), so writers succeed at once.
    bool open() {
        if (readFd_ != -1) return true;
        std::string err;
        if (path_.empty()) return false;
        if (create_ && !ensureNamedFifo(path_, err)) return false;
        readFd_ = ::open(path_.c_str(), O_RDONLY | O_NONBLOCK | O_CLOEXEC);
        if (readFd_ == -1) return false;
        keepFd_ = ::open(path_.c_str(), O_WRONLY | O_NONBLOCK | O_CLOEXEC);
        struct stat st {};
        if (::fstat(readFd_, &st) == 0) dev_ = st.st_dev, ino_ = st.st_ino;
        return true;
    }

  private:
    // True if the path still names the FIFO we have open.
    bool sameFifo() const {
        if (readFd_ == -1) return true;
        struct stat st {};
        return ::stat(path_.c_str(), &st) == 0 && st.st_dev == dev_ && st.st_ino == ino_;
    }

    std::string path_;
    bool create_ = false;
    int readFd_ = -1, keepFd_ = -1;
    dev_t dev_ = 0;
    ino_t ino_ = 0;
    std::string buffer_;
};

#endif
