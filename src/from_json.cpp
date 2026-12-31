// The tools of the system that write JSON themselves: ip, lsblk, findmnt, lscpu, journalctl and systemctl.
// The original works, and each element of its list is a record with the fields and the names that it has
// there.
#include "secrets.hpp"
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

bool is_an_option(std::string_view argument)
{
    return argument.starts_with('-');
}

bool has_no_option(const arguments &given)
{
    return std::ranges::none_of(given, is_an_option);
}

struct word_and_format {
    std::string_view word;
    std::size_t place;
};

constexpr std::array objects_of_ip{
    word_and_format{"a", place_of_an_original("ip address")},
    word_and_format{"addr", place_of_an_original("ip address")},
    word_and_format{"address", place_of_an_original("ip address")},
    word_and_format{"l", place_of_an_original("ip link")},
    word_and_format{"link", place_of_an_original("ip link")},
    word_and_format{"r", place_of_an_original("ip route")},
    word_and_format{"ro", place_of_an_original("ip route")},
    word_and_format{"route", place_of_an_original("ip route")},
    word_and_format{"n", place_of_an_original("ip neighbour")},
    word_and_format{"neigh", place_of_an_original("ip neighbour")},
    word_and_format{"neighbor", place_of_an_original("ip neighbour")},
    word_and_format{"neighbour", place_of_an_original("ip neighbour")},
    word_and_format{"ru", place_of_an_original("ip rule")},
    word_and_format{"rule", place_of_an_original("ip rule")},
    word_and_format{"maddr", place_of_an_original("ip maddress")},
    word_and_format{"maddress", place_of_an_original("ip maddress")},
    word_and_format{"tunnel", place_of_an_original("ip tunnel")},
    word_and_format{"nexthop", place_of_an_original("ip nexthop")},
};

constexpr std::array lists_of_systemctl{
    word_and_format{"list-units", place_of_an_original("unit")},
    word_and_format{"list-unit-files", place_of_an_original("unit file")},
    word_and_format{"list-timers", place_of_an_original("timer")},
    word_and_format{"list-sockets", place_of_an_original("socket unit")},
};

/// The format that belongs to the first word that is no option.
std::size_t place_of_the_word(std::span<const word_and_format> known, const arguments &given)
{
    const auto word = std::ranges::find_if_not(given, is_an_option);
    const auto found =
        word == given.end() ? known.end() : std::ranges::find(known, *word, &word_and_format::word);
    if (found == known.end())
        throw std::logic_error{"a word with no format"};
    return found->place;
}

std::size_t format_of_ip(const arguments &given)
{
    return place_of_the_word(objects_of_ip, given);
}

std::size_t format_of_systemctl(const arguments &given)
{
    return place_of_the_word(lists_of_systemctl, given);
}

/// Only what shows something. A word that changes something, such as `ip link set`, is for the original, and
/// so is one that runs another program, such as `ip netns exec`.
bool only_shows(const arguments &given)
{
    constexpr std::array<std::string_view, 4> options{"-4", "-6", "-s", "-d"};
    constexpr std::array<std::string_view, 7> verbs{"s", "sh", "show", "l", "ls", "list", "get"};
    if (!std::ranges::all_of(given | std::views::filter(is_an_option),
                             [&](std::string_view each) { return std::ranges::contains(options, each); }))
        return false;
    const arguments words(std::from_range, given | std::views::filter(std::not_fn(is_an_option)));
    return !words.empty() && std::ranges::contains(objects_of_ip, words.front(), &word_and_format::word) &&
           (words.size() == 1 || std::ranges::contains(verbs, words.at(1)));
}

/// The options that choose lines of the journal. The others choose a text or change the journal.
bool chooses_lines(const arguments &given)
{
    constexpr std::array<std::string_view, 23> known{
        "-u", "--unit",     "-n", "--lines",      "-f",     "--follow", "-b",        "--boot",
        "-p", "--priority", "-S", "--since",      "-U",     "--until",  "-k",        "--dmesg",
        "-r", "--reverse",  "-t", "--identifier", "--user", "--system", "--no-pager"};
    constexpr std::array<std::string_view, 6> with_a_file{"-g",          "--grep", "-D",
                                                          "--directory", "--file", "-q"};
    constexpr std::string_view letters_with_a_value = "unbpSUtgD";
    return std::ranges::all_of(given, [&](std::string_view each) {
        if (!is_an_option(each) || each == option_for_secrets)
            return true;
        // `--since=today` and `-n20` hold the value in the same word.
        const bool is_long = each.starts_with("--");
        const std::string_view name =
            is_long ? each.substr(0, each.find('='))
                    : each.substr(
                          0, each.size() > 2 && letters_with_a_value.contains(each.at(1)) ? 2 : each.size());
        return each == "-fu" || std::ranges::contains(known, name) ||
               std::ranges::contains(with_a_file, name);
    });
}

bool lists_units(const arguments &given)
{
    constexpr std::array<std::string_view, 6> options{"--all",  "-a",       "--failed",
                                                      "--user", "--system", "--no-pager"};
    const auto first = std::ranges::find_if_not(given, is_an_option);
    return first != given.end() &&
           std::ranges::contains(lists_of_systemctl, *first, &word_and_format::word) &&
           std::ranges::all_of(given | std::views::filter(is_an_option), [&](std::string_view each) {
               return std::ranges::contains(options, each) || each.starts_with("--type=") ||
                      each.starts_with("--state=");
           });
}

struct tool_with_json {
    std::string_view name;
    std::string_view options;
    /// The key of the list in the one object around it, or nothing where the output is the list.
    std::string_view list;
    bool (*can_do)(const arguments &);
    /// The line of the format, for arguments that `can_do` takes.
    std::size_t (*place_for)(const arguments &);
};

template <fixed_text Name> std::size_t always(const arguments &) noexcept
{
    return place_of_an_original(Name.text());
}

constexpr std::array every_tool{
    // Without the sizes: the question for them never ends where a server is gone. df has them, with a limit of time.
    tool_with_json{"findmnt",
                   "--json --bytes --list --output SOURCE,TARGET,FSTYPE,OPTIONS,VFS-OPTIONS,FS-OPTIONS,LABEL,UUID,"
                   "PARTLABEL,PARTUUID,MAJ:MIN,FSROOT,TID,ID,OPT-FIELDS,PROPAGATION", "filesystems", has_no_option,
                   always<"findmnt">},
    tool_with_json{"ip", "-json", "", only_shows, format_of_ip},
    tool_with_json{"journalctl", "--output=json --all --no-pager", "", chooses_lines, always<"journal">},
    tool_with_json{"lsblk", "--json --bytes --list --output-all", "blockdevices", has_no_option,
                   always<"block device">},
    tool_with_json{"lscpu", "--json", "lscpu", has_no_option, always<"processor">},
    tool_with_json{"systemctl", "--output=json --no-pager", "", lists_units, format_of_systemctl},
};

/// A line of the journal has times as texts of microseconds, and the arguments of its process as one text.
class journal_line
{
  public:
    explicit journal_line(bool shows_secrets) : shows_secrets_{shows_secrets} {}

    /// Changes the values of one line.
    void work_on(std::span<const value> keys, std::span<value> all) const
    {
        for (const auto &[key, held] : std::views::zip(keys, all)) {
            const auto *const name = std::get_if<std::string_view>(&key);
            const auto *const text = std::get_if<std::string_view>(&held);
            if (name == nullptr)
                continue;
            if (name->ends_with("CMDLINE")) {
                hide(text == nullptr ? std::nullopt : std::optional{*text}, held);
            } else if (name->ends_with("ENVIRON") || (text != nullptr && is_a_secret(*name, *text))) {
                // The dump of a program that ended has its whole environment in one text.
                hide(std::nullopt, held);
            } else if (text != nullptr && name->ends_with("_REALTIME_TIMESTAMP")) {
                const auto count = number_from<std::int64_t>(*text);
                if (const auto time = count ? time_of(std::chrono::sys_time<std::chrono::microseconds>{
                                                  std::chrono::microseconds{*count}})
                                            : std::nullopt)
                    held = *time;
            }
        }
    }

  private:
    [[nodiscard]] bool is_a_secret(std::string_view name, std::string_view text) const
    {
        return std::ranges::any_of(secrets_.variable(name, text), &part::is_secret);
    }

    /// The arguments are one text here, as behind `sh -c`. A value that is no text is hidden as a whole.
    void hide(std::optional<std::string_view> text, value &held) const
    {
        const std::array<std::string_view, 3> as_a_shell_runs_it{"sh", "-c", text.value_or("")};
        const std::vector<parts> found = secrets_.arguments(as_a_shell_runs_it);
        const bool has_a_secret = !text || std::ranges::any_of(found.back(), &part::is_secret);
        if (has_a_secret && !shows_secrets_)
            held = secret_view{};
    }

    bool shows_secrets_;
    secret_finder secrets_ = finder_with_the_list_of_this_system();
};

void pass_on(const tool_with_json &tool, const arguments &given, record_writer &output)
{
    arguments asked(std::from_range,
                    tool.options | std::views::split(' ') |
                        std::views::transform([](auto part) { return std::string_view{part}; }));
    asked.append_range(given |
                       std::views::filter([](std::string_view each) { return each != option_for_secrets; }));
    std::optional<journal_line> journal;
    if (tool.name == "journalctl")
        journal.emplace(std::ranges::contains(given, option_for_secrets));

    const std::size_t place = tool.place_for(given);
    running_original original{tool.name, asked};
    item_reader input{original.output()};
    const std::uint32_t kind = every_kind.at(place).tag;
    const auto write = [&](std::span<const char> item) {
        if (!is_a_record(item))
            throw std::runtime_error{std::format("{} gave an item that is no record", tool.name)};
        const fields_of_a_record fields = fields_of(item);
        // Some versions of ip write an empty object for each interface that the options leave out.
        if (fields.keys.empty() && !journal)
            return;
        std::vector<value> held(std::from_range, fields.held | std::views::transform(&owned_value::held));
        if (journal)
            journal->work_on(fields.keys, held);
        output.write_as_it_came(kind, text_of_the_shape(fields.keys), held);
        if (journal)
            output.flush();
    };
    const std::optional<field_name> name =
        tool.list.empty() ? std::nullopt : std::optional{field_name::of_the_key(tool.list)};
    while (const std::optional<std::span<const char>> item = input.next()) {
        if (!name) {
            write(*item);
            continue;
        }
        const std::optional<owned_value> found = name->find_in(*item);
        const auto *const list = found ? std::get_if<other_item>(&found->held) : nullptr;
        if (list == nullptr || list->kind != other_kind::list)
            throw std::runtime_error{std::format("{} gave no list with the name {:?}", tool.name, tool.list)};
        std::ranges::for_each(foreign::elements_of(*list), write);
    }
    original.finish();
}

} // namespace

int typed::tools::from_json(const call &from)
{
    const auto tool = std::ranges::find(every_tool, from.name, &tool_with_json::name);
    if (tool == every_tool.end() || !tool->can_do(from.given))
        return run(role::original, from, [](const arguments &, record_writer &) {});
    return run(role::source_with_options, from,
               [tool](const arguments &given, record_writer &output) { pass_on(*tool, given, output); });
}
