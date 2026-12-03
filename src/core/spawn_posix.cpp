#include "core/spawn.h"

#include "core/env.h"
#include "core/paths.h"

#include <fmt/format.h>

#include <cerrno>
#include <climits>
#include <cstring>
#include <optional>
#include <string_view>
#include <utility>
#include <vector>

#include <fcntl.h>
#include <signal.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

namespace {

// used when the descriptor limit is indeterminate
constexpr int FALLBACK_MAX_FD = 65536;

bool is_directory(const std::string &path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISDIR(st.st_mode);
}

bool is_executable_file(const std::string &path) {
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 && S_ISREG(st.st_mode) && ::access(path.c_str(), X_OK) == 0;
}

// the search path execvp uses without PATH
std::string default_search_path() {
    const std::size_t size = ::confstr(_CS_PATH, nullptr, 0);
    if (size == 0) {
        return "/usr/bin:/bin";
    }
    std::string out(size, '\0');
    ::confstr(_CS_PATH, out.data(), size);
    out.resize(size - 1);
    return out;
}

bool resolve_program(
    const std::string &program, const std::string &cwd, std::span<const std::string> environment, std::string *out,
    std::string *error) {
    if (program.find('/') != std::string::npos) {
        *out = program.starts_with('/') ? program : paths_join(cwd, program);
        if (!is_executable_file(*out)) {
            *error = fmt::format("cannot start {}: not an executable file", *out);
            return false;
        }
        return true;
    }

    const std::optional<std::string_view> path_value = env_entry_value(environment, "PATH");
    const std::string search = path_value.has_value() ? std::string{*path_value} : default_search_path();
    std::size_t start = 0;
    while (start <= search.size()) {
        std::size_t end = search.find(':', start);
        if (end == std::string::npos) {
            end = search.size();
        }
        // a relative element, including the empty one for the working directory, would depend on
        // where the host happens to run
        const std::string_view dir = std::string_view{search}.substr(start, end - start);
        if (dir.starts_with('/')) {
            std::string candidate = paths_join(dir, program);
            if (is_executable_file(candidate)) {
                *out = std::move(candidate);
                return true;
            }
        }
        start = end + 1;
    }
    *error = fmt::format("cannot start {}: not found in PATH", program);
    return false;
}

int max_descriptor() {
    const long limit = ::sysconf(_SC_OPEN_MAX);
    if (limit < 0 || limit > INT_MAX) {
        return FALLBACK_MAX_FD;
    }
    return static_cast<int>(limit);
}

// runs in the forked child of a possibly multi-threaded process: async-signal-safe calls only
[[noreturn]] void exec_detached(
    const char *path, char *const *argv, char *const *envp, const char *cwd, int max_fd, const sigset_t *mask) {
    ::setsid();
    const pid_t grandchild = ::fork();
    if (grandchild != 0) {
        ::_exit(grandchild < 0 ? 1 : 0);
    }

    if (::chdir(cwd) != 0) {
        ::_exit(127);
    }
    const int null_fd = ::open("/dev/null", O_RDWR);
    if (null_fd < 0) {
        ::_exit(127);
    }
    for (int fd = 0; fd < 3; ++fd) {
        if (::dup2(null_fd, fd) < 0) {
            ::_exit(127);
        }
    }
    for (int fd = 3; fd < max_fd; ++fd) {
        ::close(fd);
    }
    ::sigprocmask(SIG_SETMASK, mask, nullptr);
    ::execve(path, argv, envp);
    ::_exit(127);
}

// execve takes char *const[] but modifies neither the pointers nor the strings
std::vector<char *> c_string_list(std::span<const std::string> strings) {
    std::vector<char *> out;
    out.reserve(strings.size() + 1);
    for (const std::string &s : strings) {
        out.push_back(const_cast<char *>(s.c_str()));
    }
    out.push_back(nullptr);
    return out;
}

} // namespace

bool spawn_detached(
    std::span<const std::string> argv, const std::string &cwd, std::span<const std::string> environment,
    std::string *error) {
    if (argv.empty() || argv[0].empty()) {
        *error = "cannot start a process without a program";
        return false;
    }
    if (!cwd.starts_with('/')) {
        *error = fmt::format("cannot start {}: {} is not an absolute path", argv[0], cwd);
        return false;
    }
    if (!is_directory(cwd)) {
        *error = fmt::format("cannot start {}: {} is not a directory", argv[0], cwd);
        return false;
    }

    std::string path;
    if (!resolve_program(argv[0], cwd, environment, &path, error)) {
        return false;
    }

    // everything the child touches is prepared here
    const std::vector<char *> args = c_string_list(argv);
    const std::vector<char *> envp = c_string_list(environment);
    const int max_fd = max_descriptor();
    sigset_t mask;
    sigemptyset(&mask);

    const pid_t child = ::fork();
    if (child < 0) {
        *error = fmt::format("cannot start {}: fork: {}", argv[0], std::strerror(errno));
        return false;
    }
    if (child == 0) {
        exec_detached(path.c_str(), args.data(), envp.data(), cwd.c_str(), max_fd, &mask);
    }

    // the intermediate child exits right after its fork
    int status = 0;
    pid_t reaped = 0;
    while ((reaped = ::waitpid(child, &status, 0)) < 0 && errno == EINTR) {
    }
    if (reaped < 0 || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
        *error = fmt::format("cannot start {}: the second fork failed", argv[0]);
        return false;
    }
    return true;
}
