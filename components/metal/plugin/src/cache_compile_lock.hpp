#pragma once

#include <cerrno>
#include <chrono>
#include <string>
#include <thread>
#include <fcntl.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <unistd.h>

namespace hakios::metal {

class CacheCompileLock {
public:
    CacheCompileLock(const std::string& dir, const std::string& name) {
        if (dir.empty() || name.size() < 4) return;
        const std::string path = dir + "/.compile-" + name.substr(1, 3);
        fd_ = open(path.c_str(), O_RDONLY | O_CREAT | O_CLOEXEC | O_NOFOLLOW | O_NONBLOCK, 0644);
        if (fd_ < 0) return;
        struct stat st;
        if (fstat(fd_, &st) == 0 && S_ISREG(st.st_mode)) {
            const auto deadline = std::chrono::steady_clock::now() + std::chrono::seconds(5);
            do {
                if (flock(fd_, LOCK_EX | LOCK_NB) == 0) return;
                if (errno != EWOULDBLOCK && errno != EINTR) break;
                std::this_thread::sleep_for(std::chrono::milliseconds(20));
            } while (std::chrono::steady_clock::now() < deadline);
        }
        close(fd_);
        fd_ = -1;
    }
    ~CacheCompileLock() { if (fd_ >= 0) close(fd_); }
    CacheCompileLock(const CacheCompileLock&) = delete;
    CacheCompileLock& operator=(const CacheCompileLock&) = delete;
private:
    int fd_ = -1;
};

}
