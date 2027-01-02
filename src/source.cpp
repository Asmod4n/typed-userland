#include "source.hpp"

#include "record.hpp"

namespace typed
{
namespace
{

enum class files : std::uint8_t { none, some, at_least_one };

/// Each list is a text with a blank behind each word.
struct allowed_command {
    std::string_view tool;
    files names_of_files = files::none;
    /// The words that can follow the tool. One of them has to, where there are some.
    std::string_view first = {};
    std::string_view options = {};
    /// The options that a number follows.
    std::string_view options_with_a_number = {};
};

/// Every one of them only reads. `git status` is not here, because it runs programs that a repository names.
/// An option that is not here can do more than that: `git log --output=file` writes a file, and `journalctl
/// --vacuum-size=1` removes some.
constexpr std::array every_allowed_command{
    allowed_command{.tool = "date"},
    allowed_command{.tool = "df"},
    allowed_command{.tool = "env", .options = "--secrets "},
    allowed_command{.tool = "findmnt"},
    allowed_command{.tool = "free"},
    allowed_command{.tool = "id"},
    allowed_command{.tool = "lsblk"},
    allowed_command{.tool = "lscpu"},
    allowed_command{.tool = "lsmod"},
    allowed_command{.tool = "lsof"},
    allowed_command{.tool = "lspci"},
    allowed_command{.tool = "lsusb"},
    allowed_command{.tool = "ps", .options = "--secrets "},
    allowed_command{.tool = "ss"},
    allowed_command{.tool = "top", .options = "--secrets "},
    allowed_command{.tool = "uname"},
    allowed_command{.tool = "uptime"},
    allowed_command{.tool = "vmstat"},
    allowed_command{.tool = "who"},
    allowed_command{.tool = "du", .names_of_files = files::some},
    allowed_command{.tool = "find", .names_of_files = files::some},
    allowed_command{.tool = "ls", .names_of_files = files::some},
    allowed_command{.tool = "stat", .names_of_files = files::at_least_one},
    allowed_command{.tool = "wc", .names_of_files = files::at_least_one},
    allowed_command{.tool = "b2sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "md5sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "sha1sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "sha224sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "sha256sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "sha384sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "sha512sum", .names_of_files = files::at_least_one},
    allowed_command{.tool = "git", .first = "log ", .options_with_a_number = "-n "},
    allowed_command{.tool = "ip", .first = "addr address link neigh route rule "},
    allowed_command{.tool = "journalctl", .options = "-b -k -r --secrets ", .options_with_a_number = "-n "},
    allowed_command{.tool = "systemctl", .first = "list-sockets list-timers list-unit-files list-units "},
};

bool stands_in(std::string_view list, std::string_view word)
{
    return std::ranges::contains(list | std::views::split(' ') |
                                     std::views::transform([](auto part) { return std::string_view{part}; }),
                                 word);
}

std::vector<std::string> words_of(std::string_view rest)
{
    std::vector<std::string> made;
    for (skip_blanks(rest); !rest.empty(); skip_blanks(rest)) {
        if (!rest.starts_with('"')) {
            const std::string_view word = rest.substr(0, rest.find_first_of(" \""));
            made.emplace_back(word);
            rest.remove_prefix(word.size());
        } else if (std::optional<std::string> word = take_the_quoted(rest)) {
            made.push_back(*std::move(word));
        } else {
            throw std::invalid_argument{"a double quote in the command has no end"};
        }
        if (!rest.empty() && !rest.starts_with(' '))
            throw std::invalid_argument{"in a command, a double quote stands around a whole word"};
    }
    return made;
}

} // namespace

std::string in_quotes(std::string_view text, char quote)
{
    std::string made{quote};
    for (const char each : text) {
        if (each == quote)
            made += quote;
        made += each;
    }
    return made += quote;
}

std::optional<std::string> take_the_quoted(std::string_view &rest)
{
    const char quote = rest.at(0);
    std::string made;
    while (true) {
        rest.remove_prefix(1);
        const std::size_t end = rest.find(quote);
        if (end == std::string_view::npos)
            return std::nullopt;
        made += rest.substr(0, end);
        rest.remove_prefix(end);
        rest.remove_prefix(1);
        if (!rest.starts_with(quote))
            return made;
        made += quote;
    }
}

void skip_blanks(std::string_view &rest)
{
    rest.remove_prefix(std::ranges::min(rest.find_first_not_of(' '), rest.size()));
}

std::string text_of_a_command(const std::vector<std::string> &words)
{
    return words | std::views::transform([](const std::string &word) {
               return word.empty() || word.find_first_of(" \"") != std::string::npos ? in_quotes(word, '"')
                                                                                     : word;
           }) |
           std::views::join_with(' ') | std::ranges::to<std::string>();
}

std::vector<std::string> words_of_an_allowed_command(std::string_view command)
{
    const auto refuse = [command](std::string_view why) {
        throw std::invalid_argument{std::format("{:?} is not allowed here: {}", command, why)};
    };
    const std::vector<std::string> words = words_of(command);
    // A path with the end of a line or a zero in it is no word that a person writes.
    if (std::ranges::any_of(command, [](char each) { return std::bit_cast<unsigned char>(each) < ' '; }))
        refuse("it has a control character");
    const auto rule = std::ranges::find(every_allowed_command,
                                        words.empty() ? std::string_view{} : std::string_view{words.front()},
                                        &allowed_command::tool);
    if (rule == every_allowed_command.end())
        refuse(words.size() == 1 ? std::format("it is no source of records, and a list of the input is stdin.{}", words.front())
                                 : "it is no source of records");
    std::span<const std::string> rest = std::span{words}.subspan(1);
    if (!rule->first.empty()) {
        if (rest.empty() || !stands_in(rule->first, rest.front()))
            refuse(std::format("behind {} stands one of: {}", rule->tool, rule->first));
        rest = rest.subspan(1);
    }
    bool has_a_file = false;
    while (!rest.empty()) {
        const std::string &word = rest.front();
        rest = rest.subspan(1);
        if (stands_in(rule->options, word))
            continue;
        if (stands_in(rule->options_with_a_number, word)) {
            if (rest.empty() || !number_from<std::uint64_t>(rest.front()))
                refuse(std::format("a number stands behind {}", word));
            rest = rest.subspan(1);
            continue;
        }
        if (word.empty() || word.starts_with('-') || rule->names_of_files == files::none)
            refuse(std::format("{:?} is not in the list for {}", word, rule->tool));
        has_a_file = true;
    }
    if (rule->names_of_files == files::at_least_one && !has_a_file)
        refuse("it needs the name of a file");
    return words;
}

} // namespace typed
