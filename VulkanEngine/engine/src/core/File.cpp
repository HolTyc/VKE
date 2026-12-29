#include "vke/File.hpp"

#include <fcntl.h>
#include <sys/stat.h>
#include <unistd.h>

#include <cerrno>
#include <cstring>
#include <fstream>
#include <iterator>

namespace vke {

namespace fs = std::filesystem;

bool writeFileAtomic(const fs::path& path, std::string_view data, std::string& error) {
    std::error_code ec;
    const fs::path target = fs::is_symlink(path, ec) ? fs::weakly_canonical(path, ec) : path;
    auto fail = [&](const char* what) {
        error = std::string(what) + " " + target.string() + ": " + std::strerror(errno);
        return false;
    };

    struct stat existing {};
    const bool replaces = ::stat(target.c_str(), &existing) == 0;
    if (replaces && ::access(target.c_str(), W_OK) != 0) return fail("cannot write");

    // The temporary file has to share the directory: rename is only atomic
    // within one file system.
    const fs::path temp =
        target.parent_path() / ("." + target.filename().string() + "." + std::to_string(::getpid()) + ".tmp");
    ::unlink(temp.c_str()); // left by a crashed process with the same id
    const int fd = ::open(temp.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0666);
    if (fd < 0) return fail("cannot write next to");

    bool ok = !replaces || ::fchmod(fd, existing.st_mode & 07777) == 0;
    while (ok && !data.empty()) {
        const ssize_t written = ::write(fd, data.data(), data.size());
        if (written < 0 && errno == EINTR) continue;
        ok = written > 0;
        if (ok) data.remove_prefix(static_cast<size_t>(written));
    }
    ok = ok && ::fsync(fd) == 0;
    int problem = errno;
    if (::close(fd) != 0 && ok) {
        ok = false;
        problem = errno;
    }
    if (ok && ::rename(temp.c_str(), target.c_str()) != 0) {
        ok = false;
        problem = errno;
    }
    if (!ok) {
        ::unlink(temp.c_str());
        errno = problem;
        return fail("cannot write");
    }
    // Make the rename itself durable. The new content is already complete.
    const fs::path dir = target.has_parent_path() ? target.parent_path() : fs::path(".");
    if (const int dirFd = ::open(dir.c_str(), O_RDONLY | O_DIRECTORY | O_CLOEXEC); dirFd >= 0) {
        ::fsync(dirFd);
        ::close(dirFd);
    }
    return true;
}

bool readFile(const fs::path& path, std::string& data) {
    std::error_code ec;
    if (!fs::is_regular_file(path, ec)) return false; // opening a folder "succeeds"
    std::ifstream in(path, std::ios::binary);
    if (!in) return false;
    data.assign(std::istreambuf_iterator<char>(in), {});
    return !in.bad();
}

} // namespace vke
