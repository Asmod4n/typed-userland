#include "platform.hpp"

#include <dirent.h>
#include <fcntl.h>
#include <grp.h>
#include <poll.h>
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
#include <ctime>
#include <thread>
#include <memory>
#include <ranges>
#include <span>
#include <stdexcept>
#include <system_error>

namespace typed
{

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

/// The one place that opens a file by hand. A mode, the argument that can be left out, is for a new file only.
int number_of_the_opened(int folder, const char *path, int how) noexcept
{
    return ::openat(folder, path, how | O_CLOEXEC); // NOLINT(cppcoreguidelines-pro-type-vararg,*-signed-bitwise)
}

int settings_of(int file) noexcept
{
    return ::fcntl(file, F_GETFL); // NOLINT(cppcoreguidelines-pro-type-vararg)
}

bool has(int settings, int one) noexcept
{
    return (std::bit_cast<unsigned int>(settings) & std::bit_cast<unsigned int>(one)) != 0;
}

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
                                        const statx_timestamp &time, bool &one_does_not_fit)
{
    constexpr std::chrono::seconds room{1};
    constexpr std::chrono::sys_seconds first =
        std::chrono::ceil<std::chrono::seconds>(time_of_a_file::min()) + room;
    constexpr std::chrono::sys_seconds last =
        std::chrono::floor<std::chrono::seconds>(time_of_a_file::max()) - room;
    const std::chrono::sys_seconds seconds{std::chrono::seconds{time.tv_sec}};
    if ((file.stx_mask & is_there) == 0)
        return std::nullopt;
    if (seconds < first || seconds > last) {
        one_does_not_fit = true;
        return std::nullopt;
    }
    return time_of_a_file{seconds} + std::chrono::nanoseconds{time.tv_nsec};
}

} // namespace

device_parts parts_of_the_device(std::uint32_t device) noexcept
{
    return {major(device), minor(device)};
}

std::uint64_t number_of_the_device(std::uint32_t major_number, std::uint32_t minor_number) noexcept
{
    return makedev(major_number, minor_number);
}

namespace
{

/// Without a path it is the status of the open file itself.
file_status status_at(int folder, const char *path)
{
    constexpr int how = AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH | AT_NO_AUTOMOUNT;
    struct statx found {
    };
    if (::statx(folder, path, how, STATX_BASIC_STATS | STATX_BTIME, &found) != 0)
        throw std::system_error{errno, std::generic_category(), "the status of a file"};
    constexpr std::uint32_t every_permission = 07777;
    constexpr std::uint64_t bytes_of_a_block = 512;
    file_status made{.type = word_for(found.stx_mode),
                     .permissions = found.stx_mode & every_permission,
                     .size = found.stx_size,
                     .allocated = found.stx_blocks * bytes_of_a_block,
                     .inode = found.stx_ino,
                     .device = makedev(found.stx_dev_major, found.stx_dev_minor),
                     .links = found.stx_nlink,
                     .user_id = found.stx_uid,
                     .group_id = found.stx_gid,
                     .accessed = {},
                     .modified = {},
                     .changed = {},
                     .created = {},
                     .has_a_time_that_does_not_fit = false};
    made.accessed = time_from(found, STATX_ATIME, found.stx_atime, made.has_a_time_that_does_not_fit);
    made.modified = time_from(found, STATX_MTIME, found.stx_mtime, made.has_a_time_that_does_not_fit);
    made.changed = time_from(found, STATX_CTIME, found.stx_ctime, made.has_a_time_that_does_not_fit);
    made.created = time_from(found, STATX_BTIME, found.stx_btime, made.has_a_time_that_does_not_fit);
    return made;
}

} // namespace

file_status status_of(const std::filesystem::path &file)
{
    if (file.empty())
        throw std::system_error{ENOENT, std::generic_category(), "the status of a file"};
    return status_at(AT_FDCWD, file.c_str());
}

struct open_folder::state {
    struct closes {
        void operator()(DIR *folder) const noexcept { ::closedir(folder); }
    };
    std::unique_ptr<DIR, closes> folder;
    std::vector<entry> kept;
    bool has_kept_every_name = false;
    std::uint64_t device = 0;
    std::uint64_t inode = 0;

    void open(int above, const char *name)
    {
        const int number = number_of_the_opened(above, name, O_RDONLY | O_DIRECTORY | O_NOFOLLOW);
        if (number < 0)
            throw std::system_error{errno, std::generic_category(), "a folder"};
        folder.reset(::fdopendir(number));
        if (!folder) {
            const descriptor closes_it{number};
            throw std::system_error{errno, std::generic_category(), "a folder"};
        }
    }
    [[nodiscard]] int number() const
    {
        const int open = folder ? ::dirfd(folder.get()) : -1;
        if (open < 0)
            throw std::logic_error{"a folder of the walk is not open"};
        return open;
    }

    std::optional<entry> read()
    {
        for (;;) {
            errno = 0;
            const ::dirent *const found = ::readdir(folder.get());
            if (found == nullptr) {
                if (errno != 0)
                    throw std::system_error{errno, std::generic_category(), "a folder"};
                return std::nullopt;
            }
            const std::string_view name{std::data(found->d_name)};
            if (name != "." && name != "..")
                return entry{std::string{name}, found->d_type == DT_DIR, found->d_type != DT_UNKNOWN};
        }
    }
};

open_folder::open_folder(const std::filesystem::path &root) : state_{std::make_unique<state>()}
{
    state_->open(AT_FDCWD, root.c_str());
}

open_folder::open_folder(const open_folder &above, const std::string &name) : state_{std::make_unique<state>()}
{
    state_->open(above.state_->number(), name.c_str());
}

open_folder::~open_folder() = default;
open_folder::open_folder(open_folder &&) noexcept = default;
open_folder &open_folder::operator=(open_folder &&) noexcept = default;

std::optional<open_folder::entry> open_folder::next()
{
    if (!state_->kept.empty()) {
        entry last = std::move(state_->kept.back());
        state_->kept.pop_back();
        return last;
    }
    return state_->has_kept_every_name ? std::nullopt : state_->read();
}

file_status open_folder::status() const
{
    return status_at(state_->number(), "");
}

file_status open_folder::status_of(const std::string &name) const
{
    return status_at(state_->number(), name.c_str());
}

std::filesystem::path open_folder::target_of(const std::string &name) const
{
    std::string target(PATH_MAX, '\0');
    const ::ssize_t size = ::readlinkat(state_->number(), name.c_str(), target.data(), target.size());
    if (size < 0)
        throw std::system_error{errno, std::generic_category(), "a link"};
    return std::string(std::from_range, target | std::views::take(size));
}

void open_folder::close_for_now()
{
    if (!state_->folder)
        return;
    const file_status now = status();
    state_->device = now.device;
    state_->inode = now.inode;
    if (!state_->has_kept_every_name)
        while (std::optional<entry> each = state_->read())
            state_->kept.push_back(std::move(*each));
    state_->has_kept_every_name = true;
    state_->folder.reset();
}

void open_folder::open_again_above(const open_folder &below)
{
    if (state_->folder)
        return;
    state_->open(below.state_->number(), "..");
    if (const file_status now = status(); now.device != state_->device || now.inode != state_->inode)
        throw std::runtime_error{"a folder was moved to another place during the walk"};
}

held_folder::held_folder(const std::filesystem::path &folder)
    : number_{number_of_the_opened(AT_FDCWD, folder.c_str(), O_PATH | O_DIRECTORY)}
{
}

held_folder::~held_folder()
{
    if (is_there())
        ::close(number_);
}

bool held_folder::is_there() const noexcept
{
    return number_ >= 0;
}

std::filesystem::path held_folder::path() const
{
    return std::format("/proc/self/fd/{}", number_);
}

std::optional<bool> still_has_the_name(const std::filesystem::path &link, const std::filesystem::path &path) noexcept
{
    constexpr int how = AT_STATX_DONT_SYNC | AT_NO_AUTOMOUNT;
    constexpr int how_for_a_name = AT_STATX_DONT_SYNC | AT_NO_AUTOMOUNT | AT_SYMLINK_NOFOLLOW;
    struct statx file {
    };
    struct statx named {
    };
    if (::statx(AT_FDCWD, link.c_str(), how, STATX_BASIC_STATS, &file) != 0)
        return std::nullopt;
    if (file.stx_nlink == 0)
        return false;
    if (::statx(AT_FDCWD, path.c_str(), how_for_a_name, STATX_BASIC_STATS, &named) != 0)
        return errno == ENOENT || errno == ENOTDIR ? std::optional{false} : std::nullopt;
    return file.stx_ino == named.stx_ino && file.stx_dev_major == named.stx_dev_major &&
           file.stx_dev_minor == named.stx_dev_minor;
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
    // Nobody waits for it: a program that hangs at a dead server does not end.
    ::kill(state_->process, SIGTERM);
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

namespace
{

std::string what_is_there_now(std::size_t most)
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

bool the_writer_has_ended() noexcept
{
    ::pollfd input{.fd = STDIN_FILENO, .events = POLLRDHUP, .revents = 0};
    return ::poll(&input, 1, 0) != 0;
}

} // namespace

std::string start_of_the_input(std::size_t most, bool (*can_go_on)(std::string_view))
{
    constexpr std::chrono::milliseconds pause{1};
    for (;;) {
        // The question comes first, so that nothing arrives between the look and the end.
        const bool is_the_end = the_writer_has_ended();
        std::string start = what_is_there_now(most);
        if (is_the_end || start.empty() || !can_go_on(start))
            return start;
        std::this_thread::sleep_for(pause);
    }
}

void let_the_pipes_wait() noexcept
{
    for (const auto &[number, name, how] : {std::tuple{STDIN_FILENO, "/proc/self/fd/0", O_RDONLY},
                                            std::tuple{STDOUT_FILENO, "/proc/self/fd/1", O_WRONLY}}) {
        const int flags = settings_of(number);
        struct stat status {
        };
        if (flags < 0 || !has(flags, O_NONBLOCK) || ::fstat(number, &status) != 0 || !S_ISFIFO(status.st_mode))
            continue;
        // The other programs that have this pipe keep their setting.
        if (const int opened = number_of_the_opened(AT_FDCWD, name, how); opened >= 0) {
            const descriptor again{opened};
            static_cast<void>(::dup2(again.number(), number));
        }
    }
}

local_time local_time_at(std::chrono::sys_seconds time)
{
    const std::time_t seconds = std::chrono::system_clock::to_time_t(time);
    std::tm found{};
    ::tzset();
    if (::localtime_r(&seconds, &found) == nullptr)
        throw std::system_error{errno, std::generic_category(), "the local time"};
    return {found.tm_zone, std::chrono::seconds{found.tm_gmtoff}};
}

namespace
{

/// What a child writes for one mount. It is smaller than PIPE_BUF, so it arrives whole.
struct answer_in_a_pipe {
    bool kernel_says_it;
    bool covered;
    bool has_room;
    room space;
};
static_assert(std::is_trivially_copyable_v<answer_in_a_pipe> && sizeof(answer_in_a_pipe) <= PIPE_BUF);

/// This can wait for ever where a server is gone, and no signal ends it then.
answer_in_a_pipe ask(const place_of_a_mount &mount) noexcept
{
    answer_in_a_pipe made{};
    // The open file is this mount or the one above it, and starts no automatic mount.
    const int opened = number_of_the_opened(AT_FDCWD, mount.target.c_str(), O_PATH);
    if (opened < 0)
        return made;
    const descriptor file{opened};
    struct statx which {
    };
    constexpr int how = AT_EMPTY_PATH | AT_NO_AUTOMOUNT | AT_STATX_DONT_SYNC;
    if (::statx(file.number(), "", how, STATX_MNT_ID, &which) == 0 && (which.stx_mask & STATX_MNT_ID) != 0) {
        made.kernel_says_it = true;
        made.covered = which.stx_mnt_id != mount.id;
    }
    struct statvfs found {
    };
    if (made.covered || ::fstatvfs(file.number(), &found) != 0)
        return made;
    made.has_room = true;
    made.space = {.bytes_in_a_block = found.f_frsize,
                  .blocks = found.f_blocks,
                  .free_blocks = found.f_bfree,
                  .available_blocks = found.f_bavail,
                  .files = found.f_files,
                  .free_files = found.f_ffree,
                  .available_files = found.f_favail};
    return made;
}

/// Asks in a process of its own, because a thread that waits for a dead server keeps the whole process from its end.
/// Nobody waits for the child: it can stay until the server comes back.
class asking_child
{
  public:
    explicit asking_child(std::span<const place_of_a_mount> mounts)
    {
        std::array<int, 2> ends{};
        if (::pipe2(ends.data(), O_CLOEXEC) != 0)
            throw std::system_error{errno, std::generic_category(), "a pipe"};
        answers_ = std::make_unique<descriptor>(ends.front());
        const descriptor in{ends.back()};
        const ::pid_t child = ::fork();
        if (child < 0)
            throw std::system_error{errno, std::generic_category(), "a process"};
        if (child == 0)
            answer(mounts, in.number());
    }

    /// Nothing where the child gave no answer until then.
    std::optional<answer_in_a_pipe> next(std::chrono::steady_clock::time_point until)
    {
        for (;;) {
            const auto left = std::chrono::ceil<std::chrono::milliseconds>(until - std::chrono::steady_clock::now());
            ::pollfd pipe{.fd = answers_->number(), .events = POLLIN, .revents = 0};
            const int count =
                ::poll(&pipe, 1, static_cast<int>(std::ranges::max(left, std::chrono::milliseconds{0}).count()));
            if (count < 0 && errno == EINTR)
                continue;
            answer_in_a_pipe made{};
            if (count <= 0 || ::read(answers_->number(), &made, sizeof made) != sizeof made)
                return std::nullopt;
            return made;
        }
    }

  private:
    /// The child lets go of every other file, or the next program of the pipe would wait for its end.
    [[noreturn]] static void answer(std::span<const place_of_a_mount> mounts, int to) noexcept
    {
        constexpr int place = 3;
        const int nothing = number_of_the_opened(AT_FDCWD, "/dev/null", O_RDWR);
        // The end of the pipe can have one of the numbers that get another file here.
        const int kept = ::fcntl(to, F_DUPFD_CLOEXEC, place + 1); // NOLINT(cppcoreguidelines-pro-type-vararg)
        if (nothing < 0 || kept < 0 || ::dup2(kept, place) < 0)
            ::_exit(1);
        for (const int each : {STDIN_FILENO, STDOUT_FILENO, STDERR_FILENO})
            if (::dup2(nothing, each) < 0)
                ::_exit(1);
        ::close_range(place + 1, ~0U, 0);
        for (const place_of_a_mount &each : mounts) {
            const answer_in_a_pipe made = ask(each);
            if (::write(place, &made, sizeof made) != sizeof made)
                ::_exit(1);
        }
        ::_exit(0);
    }

    std::unique_ptr<descriptor> answers_;
};

answer_of_a_mount answer_from(const std::optional<answer_in_a_pipe> &came)
{
    if (!came)
        return {.came_in_time = false, .covered = {}, .space = {}};
    return {.came_in_time = true,
            .covered = came->kernel_says_it ? std::optional{came->covered} : std::nullopt,
            .space = came->has_room ? std::optional{came->space} : std::nullopt};
}

} // namespace

std::vector<answer_of_a_mount> answers_of(const std::vector<place_of_a_mount> &mounts)
{
    constexpr std::chrono::seconds limit{2};
    std::vector<answer_of_a_mount> found;
    if (mounts.empty())
        return found;
    // One child for all of them is enough as long as each one answers.
    asking_child all{mounts};
    while (found.size() != mounts.size()) {
        found.push_back(answer_from(all.next(std::chrono::steady_clock::now() + limit)));
        if (!found.back().came_in_time)
            break;
    }
    // Then each other one gets a child of its own, and all of them have the same time.
    std::vector<asking_child> children;
    for (const place_of_a_mount &each : mounts | std::views::drop(found.size()))
        children.emplace_back(std::span{&each, 1});
    const auto until = std::chrono::steady_clock::now() + limit;
    for (asking_child &each : children)
        found.push_back(answer_from(each.next(until)));
    return found;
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

namespace
{

/// The seconds of a login have 32 bits on most systems. As a number without a sign they last until 2106.
std::chrono::sys_seconds time_of(std::integral auto seconds)
{
    if constexpr (sizeof(seconds) == sizeof(std::uint32_t))
        return std::chrono::sys_seconds{std::chrono::seconds{std::bit_cast<std::uint32_t>(seconds)}};
    else
        return std::chrono::sys_seconds{std::chrono::seconds{seconds}};
}

/// 0 stands for no process, and a number below it would ask a whole group.
bool has_ended(::pid_t process) noexcept
{
    return process > 0 && ::kill(process, 0) != 0 && errno == ESRCH;
}

} // namespace

std::optional<std::vector<login>> every_login()
{
    std::error_code ignored;
    if (!std::filesystem::exists(UTMPX_FILE, ignored))
        return std::nullopt;
    std::vector<login> found;
    ::setutxent();
    while (const utmpx *const each = ::getutxent())
        if (each->ut_type == USER_PROCESS && !has_ended(each->ut_pid))
            found.push_back({text_in(each->ut_user), text_in(each->ut_line), text_in(each->ut_host),
                             time_of(each->ut_tv.tv_sec)});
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
