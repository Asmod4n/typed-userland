// The start of every tool: the switch and the formats, the question who does the work, the output and the
// exit code.
#ifndef TYPED_TOOL_HPP
#define TYPED_TOOL_HPP

#include "platform.hpp"
#include "shapes.hpp"
#include "stream.hpp"
#include "table.hpp"

#include <cstdlib>
#include <exception>
#include <iostream>
#include <set>

namespace typed
{

using arguments = std::vector<std::string_view>;

/// How a tool was started.
struct call {
    std::string_view name;
    arguments given;
    /// What the GNU tool gets: its name and the arguments.
    char *const *for_the_original;
    /// the name of the program and `ls` asks for records, as the switch does.
    bool asks_for_records;
};

enum class role {
    /// It makes records. The GNU tool runs without the switch.
    source,
    /// The same, and the tool itself has found that it can do what the options ask for.
    source_with_options,
    /// It takes records and gives records. The start of the input says whether they are records. With
    /// the switch it reads EDN and JSON too. Without it the GNU tool runs for every other input.
    filter,
    /// It takes records, and no GNU tool has its name.
    of_its_own,
    /// The same, and it gives text.
    display,
    /// The arguments ask for work that has no records, so the GNU tool runs.
    original,
};

inline constexpr int exit_code_of_an_error = 2;

/// What goes where, for the results and for the errors.
struct formats {
    format in_a_pipe = format::cbor;
    format on_a_terminal = format::edn;
    format in_a_file = format::edn;
    /// One of the variables is set, and that is the switch.
    bool are_chosen = false;

    [[nodiscard]] format for_the(output which) const noexcept
    {
        switch (destination_of(which)) {
        case destination::terminal:
            return on_a_terminal;
        case destination::file:
            return in_a_file;
        case destination::pipe:
            return in_a_pipe;
        }
        std::unreachable();
    }
};

/// TYPED_PIPE, TYPED_TERM and TYPED_FILE hold `cbor` or `edn`. Unset and empty are the same. A value that is
/// not known is an error, so that a typing mistake does not change the format without a word. Where
/// TYPED_PIPE says nothing, a tool gives to a pipe what it got from the pipe.
inline formats formats_of_the_environment()
{
    formats chosen{.in_a_pipe = format_of_the_pipeline().value_or(format::cbor)};
    const auto read = [&chosen](const char *name, format &into) {
        const char *const set = std::getenv(name);
        const std::string_view word = set == nullptr ? std::string_view{} : std::string_view{set};
        if (word.empty())
            return;
        if (word != "cbor" && word != "edn")
            throw std::invalid_argument{
                std::format("{} holds an unknown format; known are: cbor, edn", name)};
        into = word == "cbor" ? format::cbor : format::edn;
        chosen.are_chosen = true;
    };
    read("TYPED_PIPE", chosen.in_a_pipe);
    read("TYPED_TERM", chosen.on_a_terminal);
    read("TYPED_FILE", chosen.in_a_file);
    if (chosen.on_a_terminal == format::cbor)
        throw std::invalid_argument{"TYPED_TERM takes edn only: the bytes of CBOR can steer a terminal"};
    return chosen;
}

/// Takes the records. The tag before the first record of CBOR says to the next tool what comes, also where
/// there is no record. The diagnostic notation (EDN)
/// has the same tag as text, `55799(`, and one record in each line.
class record_writer
{
  public:
    void write(std::span<const char> item)
    {
        if (starts_a_free_record(item) && !is_edn())
            put_the_shape_of(item);
        put(item, !std::exchange(has_written_, true));
        if (!std::cout)
            throw std::runtime_error{"the output failed"};
    }

    /// The record brings its tag along. The compiler checks that it has the fields of its format.
    template <class Record> void write_record(const Record &made)
    {
        check_the_format<Record>();
        item_.clear();
        cbor::schema::encode(item_, made);
        write(item_);
    }

    /// The caller or an original has chosen the fields. `kind` is the number of the format, or 0.
    void write_fields(std::uint32_t kind, std::string_view shape, std::span<const value> held)
    {
        item_.clear();
        append_a_free_record(item_, kind, shape, held);
        write(item_);
    }

    /// The same for the record of an original, where a null is a null.
    void write_as_it_came(std::uint32_t kind, std::string_view shape, std::span<const value> held)
    {
        item_.clear();
        append_a_record_as_it_came(item_, kind, shape, held);
        write(item_);
    }

    /// Lets the reader of the pipe have what is there.
    void flush() { std::cout.flush(); }

    void finish()
    {
        if (!std::exchange(has_written_, true)) {
            if (is_edn())
                std::println(std::cout, "{}", no_records_in_edn);
            else
                std::cout << no_records;
        }
        std::cout.flush();
        if (!std::cout)
            throw std::runtime_error{"the output failed"};
    }

  private:
    /// A reader of free records needs the names of the fields first, and once is enough.
    void put_the_shape_of(std::span<const char> record)
    {
        const std::uint64_t number = number_of_the_shape(record);
        if (number == shape_before_)
            return;
        shape_before_ = number;
        if (!written_shapes_.insert(number).second)
            return;
        std::vector<char> shape;
        append_the_shape_of(record, shape);
        put(shape, !std::exchange(has_written_, true));
    }
    void put(std::span<const char> item, bool is_the_first)
    {
        if (is_edn())
            print_as_edn(std::cout, item, is_the_first);
        else
            std::cout << std::string_view{is_the_first ? head_of_self_described_cbor : std::string_view{}}
                      << std::string_view{item};
    }
    /// The first item goes out after the start of the input came in, so the format is known then.
    [[nodiscard]] bool is_edn()
    {
        if (!format_)
            format_ = formats_of_the_environment().for_the(output::results);
        return format_ == format::edn;
    }

    std::optional<format> format_;
    std::optional<std::uint64_t> shape_before_;
    std::set<std::uint64_t> written_shapes_;
    bool has_written_ = false;
    std::vector<char> item_;
};

/// Writes one error in one piece. The results that are complete go out first, so that an error never stands
/// inside one.
inline void write_fault(const records::error &what)
{
    format chosen = format::edn;
    try {
        chosen = formats_of_the_environment().for_the(output::errors);
    } catch (const std::invalid_argument &) {
        // A wrong name of a format is an error itself, and it comes as EDN.
        chosen = format::edn;
    }
    std::vector<char> item;
    check_the_format<records::error>();
    cbor::schema::encode(item, what);
    std::cout.flush();
    if (chosen == format::edn)
        print_as_edn(std::cerr, item, true);
    else
        std::cerr << head_of_self_described_cbor << std::string_view{item};
    std::cerr.flush();
}

/// The typed tool has almost no options. A script that uses one gets the GNU tool and its text, also with the
/// switch, because a script reads the text that it asked for.
inline bool has_an_option_of_the_original(const arguments &given, std::string_view known_option)
{
    return std::ranges::any_of(given, [known_option](std::string_view argument) {
        return argument.starts_with('-') && argument != known_option;
    });
}

/// Every word behind the first `--` is a name, also one that starts with `-`.
inline constexpr std::string_view end_of_the_options = "--";

inline bool has_an_option_before_the_names(const arguments &given, std::string_view known_option)
{
    const auto is_before = [](std::string_view argument) { return argument != end_of_the_options; };
    return has_an_option_of_the_original({std::from_range, given | std::views::take_while(is_before)},
                                         known_option);
}

/// What stands in the places of the arguments of a filter that are no option.
enum class places : std::uint8_t {
    of_files,
    /// sort takes one.
    of_one_field,
    /// The second file of uniq is the one that it writes.
    of_fields_or_an_output,
    /// The GNU cut takes no file without an option.
    of_fields_only
};

inline bool names_a_file(std::string_view word)
{
    std::error_code ignored;
    return !is_a_known_field(word.substr(0, word.find_first_of(".["))) &&
           std::filesystem::exists(word, ignored);
}

/// Says whether the input decides who works. Only then does anybody look at it, because the GNU tool never
/// waits for an input that it does not read. What the folder holds by chance never makes a file of the name
/// of a field.
inline bool could_be_for_records(const arguments &given, std::string_view known_option, places are)
{
    constexpr std::string_view option_with_a_number = "-n";
    if (has_an_option_of_the_original(given, known_option))
        return false;
    arguments words;
    bool is_a_number = false;
    for (const std::string_view each : given) {
        if (!is_a_number && !each.starts_with('-'))
            words.push_back(each);
        is_a_number = !is_a_number && each == option_with_a_number;
    }
    switch (are) {
    case places::of_files:
        return words.empty();
    case places::of_one_field:
        return words.size() < 2 && std::ranges::none_of(words, names_a_file);
    case places::of_fields_or_an_output: {
        // Nobody writes over a file before the input says that it holds a text.
        std::error_code ignored;
        return std::ranges::none_of(words, names_a_file) ||
               (words.size() == 2 && std::filesystem::exists(words.back(), ignored));
    }
    case places::of_fields_only:
        return true;
    }
    std::unreachable();
}

/// Says whether the original takes its input from the pipe with these arguments. With a file, with an option
/// that asks for something else, and in every case of doubt it does not, and then nobody may wait for the
/// input.
inline bool the_original_reads_the_input(const call &from)
{
    constexpr auto other_sources = std::to_array<std::string_view>({"--files", "--ec", "--in"});
    bool can_be_a_value = false;
    for (const std::string_view each : from.given) {
        const bool is_an_option = each.starts_with('-') && each != "-";
        const bool is_a_long_one = each.starts_with("--");
        if (!is_an_option && each != "-" && !can_be_a_value)
            return false;
        if (each == "--help" || each == "--version")
            return false;
        if (is_a_long_one && std::ranges::any_of(other_sources, [each](std::string_view name) {
                return each.starts_with(name);
            }))
            return false;
        // With one of these two, shuf reads nothing.
        if (from.name == "shuf" && is_an_option && !is_a_long_one &&
            each.find_first_of("ei") != std::string_view::npos)
            return false;
        std::error_code ignored;
        if (!is_an_option && each != "-" && std::filesystem::exists(each, ignored))
            return false;
        can_be_a_value = is_an_option;
    }
    return true;
}

/// Records are no text: `wc -l` would count the bytes 0x0a inside of numbers and say nothing.
inline void refuse_records_for_the_original(const call &from)
{
    if (input_is_a_terminal() || !the_original_reads_the_input(from))
        return;
    if (says_that_it_is_cbor(start_of_the_input(size_of_the_longest_tag, can_become_a_tag)))
        throw std::invalid_argument{
            std::format("the input holds records, and {} has these options for a text only", from.name)};
}

inline bool the_original_works(role part, const call &from, std::string_view known_option, places are)
{
    const arguments &given = from.given;
    const bool is_on = formats_of_the_environment().are_chosen || from.asks_for_records;
    switch (part) {
    case role::source:
        return !is_on || has_an_option_before_the_names(given, known_option);
    case role::source_with_options:
        return !is_on;
    case role::filter:
        if (has_an_option_of_the_original(given, known_option) || (!is_on && input_is_a_terminal()))
            return true;
        return !is_on &&
               !(could_be_for_records(given, known_option, are) &&
                 says_that_it_is_typed(start_of_the_input(size_of_the_longest_tag, can_become_a_tag)));
    case role::of_its_own:
    case role::display:
        return false;
    case role::original:
        return true;
    }
    std::unreachable();
}

template <class Work>
int run_and_report(role part, const call &from, const Work &work, std::string_view known_option, places are)
{
    try {
        let_the_pipes_wait();
        if (the_original_works(part, from, known_option, are)) {
            if (part == role::filter && has_an_option_of_the_original(from.given, known_option))
                refuse_records_for_the_original(from);
            become_the_original(from.name, from.for_the_original);
        }
        std::ios::sync_with_stdio(false);
        // std::cin stays tied to std::cout, so the output leaves whenever a tool waits for more of its input.
        // A tool needs no flush of its own for that.
        const large_buffers buffers;
        record_writer output;
        try {
            work(from.given, output);
        } catch (...) {
            if (part != role::display)
                output.finish();
            throw;
        }
        if (part != role::display)
            output.finish();
        std::cout.flush();
        if (!std::cout)
            throw std::runtime_error{"the output failed"};
        return EXIT_SUCCESS;
    } catch (const std::filesystem::filesystem_error &error) {
        write_fault({.error = error.code().message(),
                     .tool = from.name,
                     .path = std::as_bytes(std::span{error.path1().native()})});
        return exit_code_of_an_error;
    } catch (const std::exception &error) {
        write_fault({.error = error.what(), .tool = from.name, .path = {}});
        return exit_code_of_an_error;
    }
}

/// `known_option` is the one option that a filter has. An exception of the report itself, such as a full
/// memory, ends in the exit code too.
template <class Work>
int run(role part, const call &from, const Work &work, std::string_view known_option = {},
        places are = places::of_files) noexcept
{
    try {
        return run_and_report(part, from, work, known_option, are);
    } catch (...) {
        return exit_code_of_an_error;
    }
}

inline void take_no_arguments(const arguments &given)
{
    if (!given.empty())
        throw std::invalid_argument{"it takes no arguments here; the receiver chooses the fields"};
}

/// The arguments of a tool that takes names of files and no options.
inline void take_no_options(const arguments &given)
{
    for (const std::string_view argument : given)
        if (argument.starts_with('-'))
            throw std::invalid_argument{std::format(
                "{:?} is no name of a file; there are no options, because every field is always there",
                argument)};
}

/// The same for names that can stand behind `--`. It gives the names.
[[nodiscard]] inline arguments names_of_files(const arguments &given)
{
    const auto end = std::ranges::find(given, end_of_the_options);
    arguments names{given.begin(), end};
    take_no_options(names);
    names.append_range(std::ranges::subrange{end, given.end()} | std::views::drop(1));
    return names;
}

} // namespace typed

#endif
