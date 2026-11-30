#include "lib/vcs/storage.h"

#include "lib/vcs/encoding.h"

#include <cerrno>
#include <cstring>

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

namespace vcs {

namespace {

class MemoryStorage final : public Storage {
public:
    std::uint64_t size() const override { return data_.size(); }

    std::uint64_t append(std::string_view bytes) override {
        const std::uint64_t offset = data_.size();
        data_.append(bytes.data(), bytes.size());
        return offset;
    }

    std::string read(std::uint64_t offset, std::uint64_t length) const override {
        if (offset > data_.size() || length > data_.size() - offset) {
            throw Error("vcs: read past end of storage");
        }
        return data_.substr(static_cast<std::size_t>(offset), static_cast<std::size_t>(length));
    }

    void truncate(std::uint64_t length) override {
        if (length < data_.size()) {
            data_.resize(static_cast<std::size_t>(length));
        }
    }

private:
    std::string data_;
};

[[noreturn]] void fail(const std::string& what, const std::string& path) {
    throw Error("vcs: " + what + " " + path + ": " + std::strerror(errno));
}

class FileStorage final : public Storage {
public:
    FileStorage(std::string path, bool sync) : path_(std::move(path)), sync_(sync) {
        fd_ = ::open(path_.c_str(), O_RDWR | O_CREAT, 0644);
        if (fd_ < 0) {
            fail("cannot open", path_);
        }
        struct stat st {};
        if (::fstat(fd_, &st) != 0) {
            const int saved = errno;
            ::close(fd_);
            errno = saved;
            fail("cannot stat", path_);
        }
        size_ = static_cast<std::uint64_t>(st.st_size);
    }

    ~FileStorage() override { ::close(fd_); }

    FileStorage(const FileStorage&) = delete;
    FileStorage& operator=(const FileStorage&) = delete;

    std::uint64_t size() const override { return size_; }

    std::uint64_t append(std::string_view bytes) override {
        const std::uint64_t offset = size_;
        std::size_t written = 0;
        while (written < bytes.size()) {
            const ssize_t n = ::pwrite(fd_, bytes.data() + written, bytes.size() - written,
                                       static_cast<off_t>(offset + written));
            if (n < 0) {
                if (errno == EINTR) {
                    continue;
                }
                // Leave the file as it was so the next open sees no torn record.
                const int saved = errno;
                (void)::ftruncate(fd_, static_cast<off_t>(offset));
                errno = saved;
                fail("cannot write", path_);
            }
            written += static_cast<std::size_t>(n);
        }
        if (sync_ && ::fsync(fd_) != 0) {
            fail("cannot fsync", path_);
        }
        size_ += bytes.size();
        return offset;
    }

    std::string read(std::uint64_t offset, std::uint64_t length) const override {
        if (offset > size_ || length > size_ - offset) {
            throw Error("vcs: read past end of " + path_);
        }
        std::string out(static_cast<std::size_t>(length), '\0');
        std::size_t done = 0;
        while (done < out.size()) {
            const ssize_t n = ::pread(fd_, &out[done], out.size() - done, static_cast<off_t>(offset + done));
            if (n < 0 && errno == EINTR) {
                continue;
            }
            if (n <= 0) {
                fail("cannot read", path_);
            }
            done += static_cast<std::size_t>(n);
        }
        return out;
    }

    void truncate(std::uint64_t length) override {
        if (length >= size_) {
            return;
        }
        if (::ftruncate(fd_, static_cast<off_t>(length)) != 0) {
            fail("cannot truncate", path_);
        }
        size_ = length;
    }

private:
    std::string path_;
    bool sync_;
    int fd_ = -1;
    std::uint64_t size_ = 0;
};

}  // namespace

std::unique_ptr<Storage> makeMemoryStorage() { return std::make_unique<MemoryStorage>(); }

std::unique_ptr<Storage> makeFileStorage(const std::string& path, bool sync) {
    return std::make_unique<FileStorage>(path, sync);
}

}  // namespace vcs
