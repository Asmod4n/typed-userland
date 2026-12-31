// What the standard library does not have: a program that takes the place of this one, the question whether
// the output is a terminal, and all that the kernel knows about a file. No other file calls a function of the
// system.
#ifndef TYPED_PLATFORM_HPP
#define TYPED_PLATFORM_HPP

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <istream>
#include <memory>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace typed
{

/// Runs the GNU tool `name` with the arguments of this program in the place of this program. It returns only
/// by an exception.
[[noreturn]] void become_the_original(std::string_view name, char *const *argv);

/// The original at work, while this program reads what it writes. Its errors go where the errors of this
/// program go, as it writes them. The original ends with this object.
class running_original
{
  public:
    running_original(std::string_view name, const std::vector<std::string_view> &given);
    /// This program itself, which works for the tool that the first word names and gives records.
    explicit running_original(const std::vector<std::string> &command);
    running_original(const running_original &) = delete;
    running_original &operator=(const running_original &) = delete;
    running_original(running_original &&) = delete;
    running_original &operator=(running_original &&) = delete;
    ~running_original();

    [[nodiscard]] std::istream &output() noexcept;
    /// Waits for the end. An exit code other than 0 is an error.
    void finish();

  private:
    void start(const std::string &program, std::vector<std::string> words);

    struct state;
    std::unique_ptr<state> state_;
};

/// Gives std::cin and std::cout a buffer as large as a pipe is, as long as it lives. The usual one of 8 KiB
/// wakes the reader of a pipe 8 times as often. At its end it writes what is left.
class large_buffers
{
  public:
    large_buffers();
    large_buffers(const large_buffers &) = delete;
    large_buffers &operator=(const large_buffers &) = delete;
    large_buffers(large_buffers &&) = delete;
    large_buffers &operator=(large_buffers &&) = delete;
    ~large_buffers();

  private:
    struct state;
    std::unique_ptr<state> state_;
};

[[nodiscard]] bool input_is_a_terminal() noexcept;

enum class destination { terminal, file, pipe };
enum class output { results, errors };
/// Every output that is no terminal and no regular file counts as a pipe, so a socket does too.
[[nodiscard]] destination destination_of(output which) noexcept;

/// Waits for the start of the input and leaves it there for the next read. It gives up to `most` characters,
/// or none at the end of the input and where the input is no file, no pipe and no socket.
/// While `can_go_on` says that this is only a part of what it looks for, it waits for more.
[[nodiscard]] std::string start_of_the_input(std::size_t most, bool (*can_go_on)(std::string_view));

/// A pipe that somebody set to not wait would end the work in the middle, so this program opens it anew for itself.
void let_the_pipes_wait() noexcept;

struct local_time {
    std::string abbreviation;
    std::chrono::seconds offset;
};
/// By TZ, or by /etc/localtime, which can be a copy of a zone.
[[nodiscard]] local_time local_time_at(std::chrono::sys_seconds time);

using time_of_a_file = std::chrono::sys_time<std::chrono::nanoseconds>;

/// What the kernel gives for one file. Of a link it is the link itself. A time is empty where the file system
/// has none, and where it lies outside the years 1678 to 2261 that 64 bits of nanoseconds hold.
struct file_status {
    std::string_view type;
    std::uint32_t permissions;
    std::uint64_t size;
    std::uint64_t allocated;
    std::uint64_t inode;
    std::uint64_t device;
    std::uint32_t links;
    std::uint32_t user_id;
    std::uint32_t group_id;
    std::optional<time_of_a_file> accessed;
    std::optional<time_of_a_file> modified;
    std::optional<time_of_a_file> changed;
    std::optional<time_of_a_file> created;
    /// One of the times is there and does not fit.
    bool has_a_time_that_does_not_fit;
};

/// The two numbers that Linux has in the number of a device.
struct device_parts {
    std::int64_t major_number;
    std::int64_t minor_number;
};
[[nodiscard]] device_parts parts_of_the_device(std::uint32_t device) noexcept;
/// The same number as in the status of a file.
[[nodiscard]] std::uint64_t number_of_the_device(std::uint32_t major_number, std::uint32_t minor_number) noexcept;

[[nodiscard]] file_status status_of(const std::filesystem::path &file);

/// A folder that this program has open. A question about a file in it goes to this folder, wherever its name
/// leads to by now, and has no limit for the length of the path.
class open_folder
{
  public:
    /// The start of a walk. A link is an error, as everywhere here.
    explicit open_folder(const std::filesystem::path &root);
    /// The folder with this name in the one above.
    open_folder(const open_folder &above, const std::string &name);
    ~open_folder();
    open_folder(open_folder &&) noexcept;
    open_folder &operator=(open_folder &&) noexcept;
    open_folder(const open_folder &) = delete;
    open_folder &operator=(const open_folder &) = delete;

    struct entry {
        std::string name;
        /// False also where the file system does not say it.
        bool is_a_folder;
        bool has_a_known_type;
    };
    /// Nothing at the end.
    [[nodiscard]] std::optional<entry> next();
    [[nodiscard]] file_status status() const;
    [[nodiscard]] file_status status_of(const std::string &name) const;
    [[nodiscard]] std::filesystem::path target_of(const std::string &name) const;

    /// A deep tree has more folders than a program can have open. This one keeps the rest of its names.
    void close_for_now();
    /// Opens it again as the folder above this one, and throws where it is another one now.
    void open_again_above(const open_folder &below);

  private:
    struct state;
    std::unique_ptr<state> state_;
};

/// Keeps a folder of /proc, so that every file below path() is of the same process. Its number can go to a new one.
class held_folder
{
  public:
    explicit held_folder(const std::filesystem::path &folder);
    ~held_folder();
    held_folder(const held_folder &) = delete;
    held_folder &operator=(const held_folder &) = delete;
    held_folder(held_folder &&) = delete;
    held_folder &operator=(held_folder &&) = delete;
    /// False where the process has ended.
    [[nodiscard]] bool is_there() const noexcept;
    [[nodiscard]] std::filesystem::path path() const;

  private:
    int number_;
};

/// Whether the file that this link of /proc leads to still has the name `path`. Nothing where nobody can say it.
/// It asks no server for the file.
[[nodiscard]] std::optional<bool> still_has_the_name(const std::filesystem::path &link,
                                                     const std::filesystem::path &path) noexcept;

/// The name, or nothing where the system has no name for the number.
[[nodiscard]] std::optional<std::string> name_of_the_user(std::uint32_t id);
[[nodiscard]] std::optional<std::string> name_of_the_group(std::uint32_t id);

/// The room of a file system: blocks of one size, and files (inodes). `available` is what a user who is not
/// root can take.
struct room {
    std::uint64_t bytes_in_a_block;
    std::uint64_t blocks;
    std::uint64_t free_blocks;
    std::uint64_t available_blocks;
    std::uint64_t files;
    std::uint64_t free_files;
    std::uint64_t available_files;
};
/// Nothing where the file system may not be asked.

struct place_of_a_mount {
    std::string target;
    /// The number of the mount in /proc/self/mountinfo.
    std::uint64_t id;
};
struct answer_of_a_mount {
    /// A server that is gone gives no answer.
    bool came_in_time = false;
    /// Another mount lies on it. Nothing where the kernel does not say it.
    std::optional<bool> covered;
    /// Nothing where it is covered, or where this user may not ask.
    std::optional<room> space;
};
/// Asks every mount, in the same order, and waits for no more than a few seconds in all.
[[nodiscard]] std::vector<answer_of_a_mount> answers_of(const std::vector<place_of_a_mount> &mounts);

struct identity {
    std::uint32_t user_id;
    std::uint32_t group_id;
    std::vector<std::uint32_t> other_groups;
};
[[nodiscard]] identity identity_of_this_process();

struct login {
    std::string user;
    std::string terminal;
    std::string host;
    std::chrono::sys_seconds since;
};
/// Without the ones whose process has ended. Nothing where the system keeps no such list.
[[nodiscard]] std::optional<std::vector<login>> every_login();

struct name_of_the_system {
    std::string system;
    std::string node;
    std::string release;
    std::string version;
    std::string machine;
};
[[nodiscard]] name_of_the_system ask_for_the_name_of_the_system();

struct units_of_the_kernel {
    std::int64_t ticks_in_a_second;
    std::int64_t bytes_in_a_page;
};
[[nodiscard]] units_of_the_kernel ask_for_the_units_of_the_kernel();

/// Each one as the system holds it: name=value.
[[nodiscard]] std::vector<std::string> every_variable_of_the_environment();

} // namespace typed

#endif
