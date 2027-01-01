// ps and top: every process with its threads, one record each, from /proc (proc_pid_stat(5) and
// proc_pid_status(5)). top looks twice and adds how much of a processor each one took in between. With
// arguments the tool of the system works.
#include "amounts.hpp"
#include "files.hpp"
#include "proc.hpp"
#include "secrets.hpp"
#include "tools.hpp"

#include <map>
#include <thread>

namespace
{

using namespace typed;

/// The place of each value behind the name of the process in /proc/PID/stat.
enum class place : std::uint8_t {
    state = 0,
    parent = 1,
    process_group = 2,
    session = 3,
    terminal = 4,
    terminal_process_group = 5,
    kernel_flags = 6,
    minor_faults = 7,
    minor_faults_of_children = 8,
    major_faults = 9,
    major_faults_of_children = 10,
    time_of_the_program = 11,
    time_of_the_kernel = 12,
    time_of_the_program_of_children = 13,
    time_of_the_kernel_of_children = 14,
    priority = 15,
    nice = 16,
    threads = 17,
    start = 19,
    virtual_size = 20,
    resident_pages = 21,
    resident_limit = 22,
    exit_signal = 35,
    processor = 36,
    realtime_priority = 37,
    scheduling = 38,
    time_waiting_for_devices = 39,
    time_of_a_guest = 40,
    time_of_a_guest_of_children = 41,
};

state_of_a_process word_for_the_state(std::string_view letter)
{
    using enum state_of_a_process;
    constexpr std::array states{
        std::pair{"R", running}, std::pair{"S", sleeping}, std::pair{"D", waiting_for_a_device},
        std::pair{"T", stopped}, std::pair{"t", traced},   std::pair{"Z", zombie},
        std::pair{"X", dead},    std::pair{"I", idle},
    };
    for (const auto &[known, word] : states)
        if (letter == known)
            return word;
    return unknown;
}

/// The numbers of sched(7) and of include/uapi/linux/sched.h.
scheduling_of_a_process word_for_the_scheduling(std::int64_t number)
{
    using enum scheduling_of_a_process;
    constexpr std::array known{
        std::pair{0, other}, std::pair{1, first_in_first_out}, std::pair{2, round_robin}, std::pair{3, batch},
        std::pair{5, idle},  std::pair{6, deadline},           std::pair{7, extended},
    };
    for (const auto &[each, word] : known)
        if (number == each)
            return word;
    return unknown;
}

/// The name under /dev of the terminal with this number of a device (proc_pid_stat(5), tty_nr).
std::optional<std::string> name_of_the_terminal(std::uint32_t number)
{
    constexpr std::int64_t major_of_a_console = 4;
    constexpr std::int64_t first_minor_of_a_serial_line = 64;
    constexpr std::int64_t first_major_of_a_pseudo_terminal = 136;
    constexpr std::int64_t last_major_of_a_pseudo_terminal = 143;
    constexpr std::int64_t minors_of_a_major = 256;
    if (number == 0)
        return std::nullopt;
    const auto [major, minor] = parts_of_the_device(number);
    if (major >= first_major_of_a_pseudo_terminal && major <= last_major_of_a_pseudo_terminal)
        return std::format("pts/{}", (major - first_major_of_a_pseudo_terminal) * minors_of_a_major + minor);
    if (major == major_of_a_console && minor < first_minor_of_a_serial_line)
        return std::format("tty{}", minor);
    if (major == major_of_a_console)
        return std::format("ttyS{}", minor - first_minor_of_a_serial_line);
    return std::format("{}:{}", major, minor);
}

/// The name and the words behind it in a file `stat`. The name can hold a bracket and a space, so its end is
/// the last bracket.
struct stat_of_a_task {
    std::string text;
    std::size_t start_of_the_name;
    std::size_t length_of_the_name;

    [[nodiscard]] bytes name() const { return bytes_of(text).subspan(start_of_the_name, length_of_the_name); }
    [[nodiscard]] std::vector<std::string_view> words() const
    {
        return words_of(std::string_view{text}.substr(start_of_the_name + length_of_the_name + 1));
    }
};

/// Nothing where the task has ended.
std::optional<stat_of_a_task> stat_in(const std::filesystem::path &folder)
{
    std::optional<std::string> text = text_in(folder / "stat");
    if (!text)
        return std::nullopt;
    const std::size_t before_the_name = text->find('(');
    const std::size_t behind_the_name = text->rfind(')');
    if (before_the_name == std::string::npos || behind_the_name == std::string::npos)
        throw std::runtime_error{std::format("{} has no name", (folder / "stat").string())};
    return stat_of_a_task{std::move(*text), before_the_name + 1, behind_the_name - before_the_name - 1};
}

std::int64_t number_at(const std::vector<std::string_view> &words, place at)
{
    return number_in(words.at(std::to_underlying(at)));
}

std::int64_t ticks_in(const std::vector<std::string_view> &words)
{
    return number_at(words, place::time_of_the_program) + number_at(words, place::time_of_the_kernel);
}

/// What top saw first. A number of a process can go to a new one, so the start belongs to it.
struct first_look {
    std::chrono::steady_clock::time_point time;
    std::map<std::pair<std::int64_t, std::int64_t>, std::int64_t> ticks;
};

std::vector<std::filesystem::path> folders_of_the_tasks(const std::filesystem::path &folder)
{
    std::vector<std::filesystem::path> found;
    std::error_code has_ended;
    for (std::filesystem::directory_iterator each{folder, has_ended}, end; each != end;
         each.increment(has_ended))
        if (number_from<std::uint64_t>(each->path().filename().string()))
            found.push_back(each->path());
    return found;
}

class process_reader
{
  public:
    explicit process_reader(bool shows_secrets) : shows_secrets_{shows_secrets} {}

    /// Writes nothing where the process has ended.
    void write(const std::filesystem::path &process, record_writer &output)
    {
        const held_folder held{process};
        // One that ends while this program reads has a part of its files. The second look has a zombie, or
        // nothing.
        if (held.is_there() && !could_write(process, held.path(), output))
            static_cast<void>(could_write(process, held.path(), output));
    }

  private:
    /// False where the process became a zombie in between.
    bool could_write(const std::filesystem::path &process, const std::filesystem::path &folder,
                     record_writer &output)
    {
        const std::optional<stat_of_a_task> stat = stat_in(folder);
        const std::optional<std::string> status = text_in(folder / "status");
        if (!stat || !status)
            return true;
        const std::vector<std::string_view> words = stat->words();
        const std::int64_t id = number_in(process.filename().string());
        const std::int64_t ticks = ticks_in(words);
        const std::string_view state = words.at(std::to_underlying(place::state));
        constexpr std::string_view of_a_zombie = "Z";
        const std::filesystem::path files = state == of_a_zombie ? folder_with_the_files(folder) : folder;
        const std::string arguments = text_in(files / "cmdline").value_or("");
        const std::expected<target_of_a_process, std::error_code> found = target_in(folder, files / "exe");
        const std::optional<target_of_a_process> executable = found ? std::optional{*found} : std::nullopt;
        const ids users = ids_in(*status, "Uid:");
        const ids groups = ids_in(*status, "Gid:");
        const std::string io = text_in(folder / "io").value_or("");
        const std::vector<records::thread> threads = threads_in(folder, id, *stat);
        if (state != of_a_zombie) {
            const std::optional<stat_of_a_task> now = stat_in(folder);
            if (!now || now->words().at(std::to_underlying(place::state)) == of_a_zombie)
                return !now;
        }
        const auto seconds_at = [&](place at) { return seconds_of(number_at(words, at)); };
        const std::int64_t terminal_group = number_at(words, place::terminal_process_group);
        output.write_record(records::process{
            .id = id,
            .parent = number_at(words, place::parent),
            .name = stat->name(),
            .arguments = arguments_in(arguments),
            .executable = executable.transform([](const target_of_a_process &each) {
                return owned_bytes(std::from_range, bytes_of(each.path.native()));
            }),
            .executable_deleted = fixed(executable.and_then(&target_of_a_process::deleted)),
            .state = word_for_the_state(state),
            .user = name_in(users_, users.effective),
            .user_id = fixed(users.effective),
            .real_user = name_in(users_, users.real),
            .real_user_id = fixed(users.real),
            .group = name_in(groups_, groups.effective),
            .group_id = fixed(groups.effective),
            .real_group = name_in(groups_, groups.real),
            .real_group_id = fixed(groups.real),
            .terminal = number_from<std::uint32_t>(words.at(std::to_underlying(place::terminal)))
                            .and_then(name_of_the_terminal),
            .terminal_process_group = {terminal_group >= 0,
                                       std::ranges::max(terminal_group, std::int64_t{0})},
            .session = number_at(words, place::session),
            .process_group = number_at(words, place::process_group),
            .threads = number_at(words, place::threads),
            .thread_list = threads,
            .priority = number_at(words, place::priority),
            .nice = number_at(words, place::nice),
            .scheduling = word_for_the_scheduling(number_at(words, place::scheduling)),
            .realtime_priority = number_at(words, place::realtime_priority),
            .processor = number_at(words, place::processor),
            .kernel_flags = number_at(words, place::kernel_flags),
            .exit_signal = number_at(words, place::exit_signal),
            .started = start_ + length_of_a_tick() * number_at(words, place::start),
            .cpu_seconds = seconds_of(ticks),
            .user_seconds = seconds_at(place::time_of_the_program),
            .kernel_seconds = seconds_at(place::time_of_the_kernel),
            .guest_seconds = seconds_at(place::time_of_a_guest),
            .user_seconds_of_children = seconds_at(place::time_of_the_program_of_children),
            .kernel_seconds_of_children = seconds_at(place::time_of_the_kernel_of_children),
            .guest_seconds_of_children = seconds_at(place::time_of_a_guest_of_children),
            .seconds_waiting_for_devices = seconds_at(place::time_waiting_for_devices),
            .cpu_percent = fixed(percent_of_a_processor(id, number_at(words, place::start), ticks)),
            .resident = resident_in(*status).value_or(number_at(words, place::resident_pages) *
                                                      units_.bytes_in_a_page),
            .virtual_size = number_at(words, place::virtual_size),
            .shared = fixed(shared_in(*status)),
            .swapped = fixed(bytes_behind(*status, "VmSwap:")),
            .locked = fixed(bytes_behind(*status, "VmLck:")),
            .resident_limit = fixed(limit_from(words.at(std::to_underlying(place::resident_limit)))),
            .minor_faults = number_at(words, place::minor_faults),
            .major_faults = number_at(words, place::major_faults),
            .minor_faults_of_children = number_at(words, place::minor_faults_of_children),
            .major_faults_of_children = number_at(words, place::major_faults_of_children),
            .read = fixed(number_behind(io, "rchar:")),
            .written = fixed(number_behind(io, "wchar:")),
            .read_from_devices = fixed(number_behind(io, "read_bytes:")),
            .written_to_devices = fixed(number_behind(io, "write_bytes:")),
        });
        return true;
    }

  public:
    /// Every record from here on says what the process took since this look.
    void look_first()
    {
        first_look look{.time = std::chrono::steady_clock::now(), .ticks = {}};
        for (const std::filesystem::path &folder : folders_of_the_tasks("/proc"))
            if (const std::optional<stat_of_a_task> stat = stat_in(folder)) {
                const std::vector<std::string_view> words = stat->words();
                look.ticks.emplace(
                    std::pair{number_in(folder.filename().string()), number_at(words, place::start)},
                    ticks_in(words));
            }
        before_ = std::move(look);
    }

  private:
    [[nodiscard]] double seconds_of(std::int64_t ticks) const
    {
        return std::chrono::duration<double>{length_of_a_tick() * ticks}.count();
    }

    [[nodiscard]] records::thread thread_from(std::int64_t id, const stat_of_a_task &stat) const
    {
        const std::vector<std::string_view> words = stat.words();
        return {.id = id,
                .name = owned_bytes(std::from_range, stat.name()),
                .state = word_for_the_state(words.at(std::to_underlying(place::state))),
                .cpu_seconds = seconds_of(ticks_in(words))};
    }

    /// The one thread of most processes is the process itself, so its files are not read again.
    [[nodiscard]] std::vector<records::thread> threads_in(const std::filesystem::path &folder,
                                                          std::int64_t process_id,
                                                          const stat_of_a_task &of_the_process) const
    {
        if (number_at(of_the_process.words(), place::threads) == 1)
            return {thread_from(process_id, of_the_process)};
        std::vector<records::thread> found;
        for (const std::filesystem::path &task : folders_of_the_tasks(folder / "task"))
            if (const std::optional<stat_of_a_task> stat = stat_in(task))
                found.push_back(thread_from(number_in(task.filename().string()), *stat));
        return found;
    }

    [[nodiscard]] std::optional<double> percent_of_a_processor(std::int64_t id, std::int64_t start,
                                                               std::int64_t ticks) const
    {
        if (!before_)
            return std::nullopt;
        // A process that was not there at the first look has started since then.
        const auto known = before_->ticks.find({id, start});
        const double taken = seconds_of(known == before_->ticks.end() ? ticks : ticks - known->second);
        const std::chrono::duration<double> passed = std::chrono::steady_clock::now() - before_->time;
        constexpr double whole = 100;
        return taken / passed.count() * whole;
    }

    static std::optional<std::string> name_in(known_names &names, std::optional<std::uint32_t> id)
    {
        return id ? std::optional<std::string>{names.of(*id)} : std::nullopt;
    }

    struct ids {
        std::optional<std::uint32_t> real;
        std::optional<std::uint32_t> effective;
    };
    static ids ids_in(std::string_view status, std::string_view name)
    {
        const std::vector<std::string_view> found = words_of(line_of(status, name).value_or(""));
        if (found.size() < 2)
            return {};
        return {number_from<std::uint32_t>(found.at(0)), number_from<std::uint32_t>(found.at(1))};
    }

    /// The number in `stat` is only near to this one (proc_pid_stat(5)). Threads of the kernel and zombies
    /// have none.
    static std::optional<std::int64_t> resident_in(std::string_view status)
    {
        constexpr std::int64_t bytes_in_a_unit = 1024;
        const std::vector<std::string_view> found = words_of(line_of(status, "VmRSS:").value_or(""));
        return found.empty() ? std::nullopt
                             : number_from<std::int64_t>(found.front()).transform([](std::int64_t units) {
                                   return units * bytes_in_a_unit;
                               });
    }

    static std::optional<std::uint64_t> shared_in(std::string_view status)
    {
        const std::optional<std::uint64_t> of_files = bytes_behind(status, "RssFile:");
        const std::optional<std::uint64_t> of_memory = bytes_behind(status, "RssShmem:");
        return of_files && of_memory ? std::optional{sum_of(*of_files, *of_memory)} : std::nullopt;
    }

    /// Nothing where there is no limit.
    static std::optional<std::uint64_t> limit_from(std::string_view word)
    {
        const std::optional<std::uint64_t> limit = number_from<std::uint64_t>(word);
        return limit == greatest ? std::nullopt : limit;
    }

    /// Each argument ends with a zero. A process that wrote over its arguments can leave the last one off.
    [[nodiscard]] std::vector<guarded_text> arguments_in(std::string_view all) const
    {
        std::vector<std::string_view> found;
        for (std::size_t first = 0; first < all.size();) {
            const std::size_t end = std::ranges::min(all.find('\0', first), all.size());
            found.push_back(all.substr(first, end - first));
            first = end + 1;
        }
        return {std::from_range, secrets_.arguments(found) | std::views::transform([this](const parts &each) {
                                     return guarded(each, shows_secrets_);
                                 })};
    }

    [[nodiscard]] std::chrono::nanoseconds length_of_a_tick() const
    {
        return std::chrono::nanoseconds{std::chrono::seconds{1}} / units_.ticks_in_a_second;
    }

    static time_point start_of_the_system()
    {
        const std::optional<std::string> stat = text_in("/proc/stat");
        const std::optional<std::string_view> seconds =
            stat ? line_of(*stat, "btime ") : std::optional<std::string_view>{};
        if (!seconds)
            throw std::runtime_error{"/proc/stat has no time of the start"};
        return time_point{std::chrono::seconds{number_in(*seconds)}};
    }

    bool shows_secrets_;
    secret_finder secrets_ = finder_with_the_list_of_this_system();
    units_of_the_kernel units_ = ask_for_the_units_of_the_kernel();
    time_point start_ = start_of_the_system();
    known_names users_{name_of_the_user};
    known_names groups_{name_of_the_group};
    std::optional<first_look> before_;
};

void list_the_processes(const arguments &given, record_writer &output)
{
    process_reader reader{!given.empty()};
    for (const std::filesystem::path &folder : folders_of_the_tasks("/proc"))
        reader.write(folder, output);
}

/// It ends after one round, so that the next tool of the pipe can sort.
void list_what_the_processes_take(const arguments &given, record_writer &output)
{
    constexpr std::chrono::seconds between_the_looks{1};
    process_reader reader{!given.empty()};
    reader.look_first();
    std::this_thread::sleep_for(between_the_looks);
    for (const std::filesystem::path &folder : folders_of_the_tasks("/proc"))
        reader.write(folder, output);
}

role role_for(const arguments &given)
{
    return given.empty() || given == arguments{option_for_secrets} ? role::source : role::original;
}

} // namespace

int typed::tools::ps(const call &from)
{
    return run(role_for(from.given), from, list_the_processes, option_for_secrets);
}

int typed::tools::top(const call &from)
{
    return run(role_for(from.given), from, list_what_the_processes_take, option_for_secrets);
}
