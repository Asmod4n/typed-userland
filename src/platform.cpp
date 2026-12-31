#include "platform.hpp"

#include <fcntl.h>
#include <grp.h>
#include <mntent.h>
#include <pwd.h>
#include <signal.h>
#include <spawn.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/sysmacros.h>
#include <sys/utsname.h>
#include <sys/wait.h>
#include <unistd.h>
#include <utmpx.h>

#include <ext/stdio_filebuf.h>

#include <algorithm>
#include <array>
#include <cerrno>
#include <cstdio>
#include <filesystem>
#include <format>
#include <iostream>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <system_error>

namespace typed
{

namespace
{

std::string_view word_for(std::uint32_t mode)
{
    switch (mode & S_IFMT) {
    case S_IFREG:
        return "file";
    case S_IFDIR:
        return "folder";
    case S_IFLNK:
        return "link";
    case S_IFBLK:
        return "block";
    case S_IFCHR:
        return "character";
    case S_IFIFO:
        return "pipe";
    case S_IFSOCK:
        return "socket";
    default:
        return "unknown";
    }
}

/// The room of one second at both ends keeps the sum with the nanoseconds inside the 64 bits.
std::optional<time_of_a_file> time_from(const struct statx &file, unsigned int is_there,
                                        const statx_timestamp &time)
{
    constexpr std::chrono::seconds room{1};
    constexpr std::chrono::sys_seconds first =
        std::chrono::ceil<std::chrono::seconds>(time_of_a_file::min()) + room;
    constexpr std::chrono::sys_seconds last =
        std::chrono::floor<std::chrono::seconds>(time_of_a_file::max()) - room;
    const std::chrono::sys_seconds seconds{std::chrono::seconds{time.tv_sec}};
    if ((file.stx_mask & is_there) == 0 || seconds < first || seconds > last)
        return std::nullopt;
    return time_of_a_file{seconds} + std::chrono::nanoseconds{time.tv_nsec};
}

} // namespace

device_parts parts_of_the_device(std::uint32_t device) noexcept
{
    return {major(device), minor(device)};
}

file_status status_of(const std::filesystem::path &file)
{
    struct statx found {
    };
    if (::statx(AT_FDCWD, file.c_str(), AT_SYMLINK_NOFOLLOW, STATX_BASIC_STATS | STATX_BTIME, &found) != 0)
        throw std::system_error{errno, std::generic_category(), "the status of a file"};
    constexpr std::uint32_t every_permission = 07777;
    constexpr std::uint64_t bytes_of_a_block = 512;
    return {.type = word_for(found.stx_mode),
            .permissions = found.stx_mode & every_permission,
            .size = found.stx_size,
            .allocated = found.stx_blocks * bytes_of_a_block,
            .inode = found.stx_ino,
            .device = makedev(found.stx_dev_major, found.stx_dev_minor),
            .links = found.stx_nlink,
            .user_id = found.stx_uid,
            .group_id = found.stx_gid,
            .accessed = time_from(found, STATX_ATIME, found.stx_atime),
            .modified = time_from(found, STATX_MTIME, found.stx_mtime),
            .changed = time_from(found, STATX_CTIME, found.stx_ctime),
            .created = time_from(found, STATX_BTIME, found.stx_btime)};
}

std::optional<std::string> name_of_the_user(std::uint32_t id)
{
    const passwd *const found = ::getpwuid(id);
    return found == nullptr ? std::nullopt : std::optional<std::string>{found->pw_name};
}

std::optional<std::string> name_of_the_group(std::uint32_t id)
{
    const group *const found = ::getgrgid(id);
    return found == nullptr ? std::nullopt : std::optional<std::string>{found->gr_name};
}

namespace
{

/// Some tools, such as ip, stand only in the folder for the administrator.
std::filesystem::path path_of_the_original(std::string_view name)
{
    std::filesystem::path original = std::filesystem::path{ORIGINAL_TOOLS_DIR} / name;
    if (const std::filesystem::path other = std::filesystem::path{ORIGINAL_ADMIN_TOOLS_DIR} / name;
        !std::filesystem::exists(original) && std::filesystem::exists(other))
        original = other;
    if (std::filesystem::equivalent(original, "/proc/self/exe"))
        throw std::runtime_error{original.string() + " is this program and not the original"};
    return original;
}

} // namespace

void become_the_original(std::string_view name, char *const *argv)
{
    const std::filesystem::path original = path_of_the_original(name);
    ::execv(original.c_str(), argv);
    throw std::system_error{errno, std::generic_category(), original.string()};
}

struct large_buffers::state {
    static constexpr std::size_t size = 64UZ * 1024UZ;
    __gnu_cxx::stdio_filebuf<char> for_the_input{stdin, std::ios::in, size};
    __gnu_cxx::stdio_filebuf<char> for_the_output{stdout, std::ios::out, size};
    std::streambuf *input_before = std::cin.rdbuf(&for_the_input);
    std::streambuf *output_before = std::cout.rdbuf(&for_the_output);
};

large_buffers::large_buffers() : state_{std::make_unique<state>()} {}

large_buffers::~large_buffers()
{
    std::cout.flush();
    std::cin.rdbuf(state_->input_before);
    std::cout.rdbuf(state_->output_before);
}

bool input_is_a_terminal() noexcept
{
    return ::isatty(STDIN_FILENO) == 1;
}

destination destination_of(output which) noexcept
{
    const int number = which == output::results ? STDOUT_FILENO : STDERR_FILENO;
    if (::isatty(number) == 1)
        return destination::terminal;
    struct stat status {
    };
    return ::fstat(number, &status) == 0 && S_ISREG(status.st_mode) ? destination::file : destination::pipe;
}

namespace
{

class descriptor
{
  public:
    explicit descriptor(int number) noexcept : number_{number} {}
    descriptor(const descriptor &) = delete;
    descriptor &operator=(const descriptor &) = delete;
    descriptor(descriptor &&) = delete;
    descriptor &operator=(descriptor &&) = delete;
    ~descriptor() { ::close(number_); }
    [[nodiscard]] int number() const noexcept { return number_; }

  private:
    int number_;
};

} // namespace

struct running_original::state {
    std::string name;
    ::pid_t process = 0;
    bool has_ended = false;
    __gnu_cxx::stdio_filebuf<char> buffer;
    std::istream output{&buffer};
};

running_original::running_original(std::string_view name, const std::vector<std::string_view> &given)
    : state_{std::make_unique<state>()}
{
    state_->name = name;
    std::vector<std::string> words{state_->name};
    words.insert(words.end(), given.begin(), given.end());
    start(path_of_the_original(name).string(), std::move(words));
}

running_original::running_original(const std::vector<std::string> &command)
    : state_{std::make_unique<state>()}
{
    state_->name = command.at(0);
    // The kernel names the file that runs now, so nobody can put another program in its place.
    std::vector<std::string> words{"this-program"};
    words.append_range(command);
    start("/proc/self/exe", std::move(words));
}

void running_original::start(const std::string &program, std::vector<std::string> words)
{
    std::vector<char *> argv(std::from_range,
                             words | std::views::transform([](std::string &word) { return word.data(); }));
    argv.push_back(nullptr);

    std::array<int, 2> ends{};
    if (::pipe2(ends.data(), O_CLOEXEC) != 0)
        throw std::system_error{errno, std::generic_category(), "a pipe"};
    const descriptor in{ends.back()};
    state_->buffer = __gnu_cxx::stdio_filebuf<char>{ends.front(), std::ios::in | std::ios::binary};

    ::posix_spawn_file_actions_t actions{};
    int fault = ::posix_spawn_file_actions_init(&actions);
    if (fault == 0)
        fault = ::posix_spawn_file_actions_adddup2(&actions, in.number(), STDOUT_FILENO);
    if (fault == 0)
        fault = ::posix_spawn(&state_->process, program.c_str(), &actions, nullptr, argv.data(), ::environ);
    ::posix_spawn_file_actions_destroy(&actions);
    if (fault != 0)
        throw std::system_error{fault, std::generic_category(), program};
}

running_original::~running_original()
{
    if (state_->has_ended || state_->process <= 0)
        return;
    ::kill(state_->process, SIGTERM);
    ::waitpid(state_->process, nullptr, 0);
}

std::istream &running_original::output() noexcept
{
    return state_->output;
}

void running_original::finish()
{
    int status = 0;
    while (::waitpid(state_->process, &status, 0) < 0)
        if (errno != EINTR)
            throw std::system_error{errno, std::generic_category(), state_->name};
    state_->has_ended = true;
    if (WIFSIGNALED(status))
        throw std::runtime_error{std::format("{} was ended by signal {}", state_->name, WTERMSIG(status))};
    if (WEXITSTATUS(status) != 0)
        throw std::runtime_error{
            std::format("{} ended with exit code {}", state_->name, WEXITSTATUS(status))};
}

std::string start_of_the_input(std::size_t most)
{
    struct stat input {
    };
    if (::fstat(STDIN_FILENO, &input) != 0)
        return {};
    std::string start(most, '\0');
    ::ssize_t count = 0;
    if (S_ISREG(input.st_mode)) {
        count = ::pread(STDIN_FILENO, start.data(), start.size(), ::lseek(STDIN_FILENO, 0, SEEK_CUR));
    } else if (S_ISSOCK(input.st_mode)) {
        count = ::recv(STDIN_FILENO, start.data(), start.size(), MSG_PEEK);
    } else if (S_ISFIFO(input.st_mode)) {
        std::array<int, 2> ends{};
        if (::pipe2(ends.data(), O_CLOEXEC) != 0)
            throw std::system_error{errno, std::generic_category(), "a pipe"};
        const descriptor out{ends.front()};
        const descriptor in{ends.back()};
        // tee copies from pipe to pipe and takes nothing out of the first.
        if (::tee(STDIN_FILENO, in.number(), start.size(), 0) > 0)
            count = ::read(out.number(), start.data(), start.size());
    }
    return std::string(std::from_range, start | std::views::take(std::ranges::max(count, ::ssize_t{0})));
}

std::vector<mount> every_mount()
{
    struct closes {
        void operator()(std::FILE *file) const noexcept { ::endmntent(file); }
    };
    const std::unique_ptr<std::FILE, closes> table{::setmntent("/proc/self/mounts", "r")};
    if (!table)
        throw std::system_error{errno, std::generic_category(), "/proc/self/mounts"};
    std::vector<mount> found;
    while (const mntent *const each = ::getmntent(table.get()))
        found.push_back({each->mnt_fsname, each->mnt_dir, each->mnt_type});
    return found;
}

std::optional<room> room_of(const std::string &target) noexcept
{
    struct statvfs found {
    };
    if (::statvfs(target.c_str(), &found) != 0)
        return std::nullopt;
    return room{.bytes_in_a_block = found.f_frsize,
                .blocks = found.f_blocks,
                .free_blocks = found.f_bfree,
                .available_blocks = found.f_bavail,
                .files = found.f_files,
                .free_files = found.f_ffree,
                .available_files = found.f_favail};
}

identity identity_of_this_process()
{
    const int count = ::getgroups(0, nullptr);
    if (count < 0)
        throw std::system_error{errno, std::generic_category(), "the groups"};
    identity found{.user_id = ::geteuid(), .group_id = ::getegid(), .other_groups = {}};
    std::vector<gid_t> groups(std::from_range, std::views::repeat(gid_t{}, count));
    if (::getgroups(count, groups.data()) != count)
        throw std::system_error{errno, std::generic_category(), "the groups"};
    found.other_groups = std::move(groups);
    return found;
}

namespace
{

/// The system fills these fields with zeros, and a full one has no zero at its end.
std::string text_in(std::span<const char> field)
{
    return std::string(std::from_range, field | std::views::take_while([](char each) { return each != 0; }));
}

} // namespace

std::vector<login> every_login()
{
    std::vector<login> found;
    ::setutxent();
    while (const utmpx *const each = ::getutxent())
        if (each->ut_type == USER_PROCESS)
            found.push_back({text_in(each->ut_user), text_in(each->ut_line), text_in(each->ut_host),
                             std::chrono::sys_seconds{std::chrono::seconds{each->ut_tv.tv_sec}}});
    ::endutxent();
    return found;
}

name_of_the_system ask_for_the_name_of_the_system()
{
    utsname found{};
    if (::uname(&found) != 0)
        throw std::system_error{errno, std::generic_category(), "the name of the system"};
    return {text_in(found.sysname), text_in(found.nodename), text_in(found.release), text_in(found.version),
            text_in(found.machine)};
}

units_of_the_kernel ask_for_the_units_of_the_kernel()
{
    const units_of_the_kernel units{::sysconf(_SC_CLK_TCK), ::sysconf(_SC_PAGESIZE)};
    if (units.ticks_in_a_second <= 0 || units.bytes_in_a_page <= 0)
        throw std::runtime_error{"the system gives no length of a tick or no size of a page"};
    return units;
}

std::vector<std::string> every_variable_of_the_environment()
{
    std::vector<std::string> found;
    if (::environ != nullptr)
        for (const char *const each :
             std::ranges::subrange(::environ, std::unreachable_sentinel) |
                 std::views::take_while([](const char *variable) { return variable != nullptr; }))
            found.emplace_back(each);
    return found;
}

} // namespace typed
