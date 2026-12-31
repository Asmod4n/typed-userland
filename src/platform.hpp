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
[[nodiscard]] std::string start_of_the_input(std::size_t most);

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
};

/// The two numbers that Linux has in the number of a device.
struct device_parts {
    std::int64_t major_number;
    std::int64_t minor_number;
};
[[nodiscard]] device_parts parts_of_the_device(std::uint32_t device) noexcept;

[[nodiscard]] file_status status_of(const std::filesystem::path &file);

/// The name, or nothing where the system has no name for the number.
[[nodiscard]] std::optional<std::string> name_of_the_user(std::uint32_t id);
[[nodiscard]] std::optional<std::string> name_of_the_group(std::uint32_t id);

struct mount {
    std::string source;
    std::string target;
    std::string type;
};
[[nodiscard]] std::vector<mount> every_mount();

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
[[nodiscard]] std::optional<room> room_of(const std::string &target) noexcept;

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
[[nodiscard]] std::vector<login> every_login();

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
