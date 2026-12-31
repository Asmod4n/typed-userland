#include "completion.hpp"

#include "formats.hpp"

#include <algorithm>
#include <array>
#include <filesystem>
#include <locale>
#include <utility>

namespace typed
{
namespace
{

// ---- The scripts

/// `_comps` holds what completed a tool before. It stays, and works wherever this program says nothing. The line goes to
/// the program through a pipe: `<<<` would make a file of it.
constexpr std::string_view script_of_zsh = R"zsh(# The Tab key for the records of typed-userland. In .zshrc, behind compinit: eval "$(typed-userland completion zsh)"
if (( $+functions[compdef] )); then
typeset -g _typed_userland_program='@PROGRAM@'
typeset -ga _typed_userland_tools=(@TOOLS@)
typeset -gA _typed_userland_before

# The tools that are links to the program here. An alias, a function or a builtin with the same name goes first.
_typed_userland_names() {
    local tool
    reply=()
    for tool in $_typed_userland_tools; do
        case ${aliases[$tool]-} in
            ("") [[ -z ${functions[$tool]+x}${builtins[$tool]+x} && ${commands[$tool]-} && ${commands[$tool]:A} == $_typed_userland_program ]] || continue ;;
            ("typed-userland $tool") ;;
            ("ls --color=auto") [[ $tool == ls && ${commands[ls]-} && ${commands[ls]:A} == $_typed_userland_program ]] || continue ;;
            (*) continue ;;
        esac
        reply+=($tool)
    done
}

# The status is 0 where the program knows the place, also where nothing fits.
_typed_userland_try() {
    local answer line
    local -a reply words_here shown
    [[ -x $_typed_userland_program ]] || return 1
    _typed_userland_names
    answer=$(print -r -- "$reply"; print -rn -- "$PREBUFFER$LBUFFER") || return 1
    answer=$(print -rn -- "$answer" | $_typed_userland_program complete zsh 2>/dev/null) || return 1
    for line in ${(f)answer}; do
        words_here+=("${line%%$'\t'*}")
        shown+=("${line%%$'\t'*}  -- ${line#*$'\t'}")
    done
    compadd -S ' ' -r ' ,' -l -d shown -a words_here
    return 0
}

_typed_userland() {
    local tool=$1 before=${_typed_userland_before[$1]-}
    if [[ $tool == -command- ]]; then
        [[ $PREBUFFER$LBUFFER == *'|'* ]] && _typed_userland_try
        eval "${before:-_command_names -e}"
        return
    fi
    _typed_userland_try && return
    if [[ $tool == typed-userland ]]; then
        (( CURRENT > 2 )) || return 1
        shift words
        (( CURRENT-- ))
        _normal
        return
    fi
    eval "${before:-_default}"
}

() {
    local tool
    for tool in @ANSWERED@typed-userland -command-; do
        [[ ${_comps[$tool]-} == _typed_userland\ * ]] || _typed_userland_before[$tool]=${_comps[$tool]-}
        _comps[$tool]="_typed_userland $tool"
    done
}
else
    print -u2 'typed-userland: compinit comes first in .zshrc, and then this script'
fi
)zsh";

/// fish adds the completions of several files. The ones that were there before get the condition that this program says
/// nothing.
constexpr std::string_view script_of_fish = R"fish(# The Tab key for the records of typed-userland. In config.fish: typed-userland completion fish | source
set -g __typed_userland_program '@PROGRAM@'
set -g __typed_userland_tools @TOOLS@

# The tools on the line that are links to the program here. The function `ls` of fish only adds an option.
function __typed_userland_names
    for tool in $__typed_userland_tools
        string match -q -- "*$tool*" "$argv"; or continue
        if functions -q $tool
            test $tool = ls; and string match -q -- "$__fish_data_dir/*" (functions --details ls); or continue
        end
        set -l found (command -s $tool); or continue
        test (path resolve -- $found) = $__typed_userland_program; and echo $tool
    end
end

# The status is 0 where the program knows the place. The answer stays for __typed_userland_answer.
function __typed_userland_knows
    set -l line (commandline -c | string collect)
    set -l asked "$PWD $TYPED_PIPE $TYPED_TERM $TYPED_FILE $line"
    if test "$asked" != "$__typed_userland_asked"
        set -g __typed_userland_asked $asked
        set -g __typed_userland_status 1
        if test -x $__typed_userland_program
            set -l names (__typed_userland_names $line)
            set -g __typed_userland_answer (printf '%s\n%s\n' "$names" "$line" | $__typed_userland_program complete fish 2>/dev/null)
            set -g __typed_userland_status $pipestatus[2]
        end
    end
    test $__typed_userland_status -eq 0
end

for tool in @ANSWERED@
    complete -C "$tool -" >/dev/null 2>&1
    set -l before (complete -c $tool | string match -v -- '*__typed_userland_answer*')
    complete -c $tool -e
    for each in $before
        # The script can be there already.
        string match -q -- '*__typed_userland_knows*' $each; or set each "$each -n 'not __typed_userland_knows'"
        eval "$each"
    end
    complete -c $tool -n __typed_userland_knows -f -k -a '(printf "%s\n" $__typed_userland_answer)'
end
complete -c typed-userland -e
complete -c typed-userland -n __typed_userland_knows -f -k -a '(printf "%s\n" $__typed_userland_answer)'
)fish";

// ---- The line of the shell

/// One command of a pipeline.
struct command {
    std::vector<std::string> words;
};
struct line_of_a_shell {
    /// The pipeline at the end of the line. The last command goes up to the cursor.
    std::vector<command> pipeline;
    /// The word at the cursor is not in the words. It can be empty.
    std::string begun;
};

/// Takes the line apart as a shell does. It gives nothing where the cursor stands in a quote, at the name of a file
/// behind `<` or `>`, or behind something that only the shell itself can read.
class reader_of_a_line
{
  public:
    reader_of_a_line(std::string_view line, bool is_fish) : rest_{line}, is_fish_{is_fish} {}

    std::optional<line_of_a_shell> read()
    {
        while (!rest_.empty())
            if (!take_one())
                return std::nullopt;
        if (is_a_name_of_a_file_)
            return std::nullopt;
        return line_of_a_shell{std::move(open_.back()), std::move(word_).value_or("")};
    }

  private:
    using pipeline = std::vector<command>;

    char take()
    {
        const char first = rest_.front();
        rest_.remove_prefix(1);
        return first;
    }
    bool took(char wanted)
    {
        if (!rest_.starts_with(wanted))
            return false;
        rest_.remove_prefix(1);
        return true;
    }
    std::string &word() { return word_ ? *word_ : word_.emplace(); }

    void end_the_word()
    {
        if (word_ && !std::exchange(is_a_name_of_a_file_, false))
            open_.back().back().words.push_back(std::move(*word_));
        word_.reset();
    }
    void end_the_pipeline()
    {
        end_the_word();
        open_.back() = pipeline(1);
    }

    /// Says whether the rest of the line can be read.
    bool take_one()
    {
        const char each = take();
        switch (each) {
        case ' ':
        case '\t':
            end_the_word();
            return true;
        case '\n':
        case ';':
            end_the_pipeline();
            return true;
        case '&':
            return take_an_and();
        case '|':
            if (took('|')) {
                end_the_pipeline();
                return true;
            }
            took('&');
            end_the_word();
            open_.back().emplace_back();
            return true;
        case '(':
            // `$(`, `<(` and `(` have a line of their own. It is a part of the word that stands before it.
            before_.push_back(word_);
            word_.reset();
            open_.emplace_back(1);
            return true;
        case ')':
            if (before_.empty())
                return false;
            open_.pop_back();
            word_ = std::move(before_.back()).value_or("") + "()";
            before_.pop_back();
            return true;
        case '<':
        case '>':
            return take_a_redirection();
        case '\'':
            return take_up_to(each, false);
        case '"':
            return take_up_to(each, true);
        case '\\':
            if (rest_.empty())
                return false;
            if (!took('\n'))
                word() += take();
            return true;
        case '`':
            return false;
        case '#':
            // It can start a comment, and zsh asks an option for that.
            if (!word_)
                return false;
            word() += each;
            return true;
        case '$':
            // `$'...'` has rules of its own.
            if (!is_fish_ && (rest_.starts_with('\'') || rest_.starts_with('"')))
                return false;
            word() += each;
            return true;
        default:
            word() += each;
            return true;
        }
    }

    bool take_an_and()
    {
        if (rest_.starts_with('>') || rest_.starts_with('|')) {
            end_the_word();
            const bool is_a_redirection = take() == '>';
            took('>');
            is_a_name_of_a_file_ = is_a_redirection;
            if (!is_a_redirection)
                end_the_pipeline();
            return true;
        }
        took('&');
        end_the_pipeline();
        return true;
    }

    bool take_a_redirection()
    {
        if (rest_.starts_with('(')) {
            word() += "file of ";
            return true;
        }
        // The text up to a word of the person follows, and it is no command. `<<<` takes one word.
        if (rest_.starts_with('<') && !rest_.starts_with("<<"))
            return false;
        const auto is_a_digit = [](char each) { return each >= '0' && each <= '9'; };
        // `2>` names the output and no argument.
        if (word_ && std::ranges::all_of(*word_, is_a_digit))
            word_.reset();
        end_the_word();
        while (took('<') || took('>') || took('&') || took('|') || took('!'))
            continue;
        is_a_name_of_a_file_ = true;
        return true;
    }

    bool take_up_to(char quote, bool has_escapes)
    {
        std::string &held = word();
        while (!rest_.empty()) {
            const char each = take();
            if (each == quote)
                return true;
            if (each == '\\' && !rest_.empty() &&
                (has_escapes || (is_fish_ && (rest_.front() == quote || rest_.front() == '\\'))))
                held += take();
            else
                held += each;
        }
        return false;
    }

    std::string_view rest_;
    /// fish has other rules for quotes.
    bool is_fish_;
    std::optional<std::string> word_;
    bool is_a_name_of_a_file_ = false;
    /// The pipelines that are open, one in the other. There is always one.
    std::vector<pipeline> open_ = std::vector<pipeline>(1, pipeline(1));
    /// For each bracket that is open, the start of the word before it.
    std::vector<std::optional<std::string>> before_;
};

/// `NAME=value`
bool sets_a_variable(std::string_view word)
{
    const std::string_view name = word.substr(0, word.find('='));
    return name.size() < word.size() && !name.empty() && std::ranges::all_of(name, [](char each) {
        return std::isalnum(each, std::locale::classic()) || each == '_';
    });
}

// ---- The fields

struct field {
    std::string_view name;
    std::optional<sort_of_value> sort;
    /// The values, where there are only a few.
    std::span<const std::string_view> words;
    bool can_be_absent;
};
using fields = std::vector<field>;

fields fields_of_the_format(const format_of_a_record &format)
{
    fields made;
    for (const auto &[name, sort, words, can_be_absent] :
         std::views::zip(format.names, format.sorts, format.words, format.can_be_absent))
        made.push_back({name, sort, words, can_be_absent});
    return made;
}

std::string description_of(const field &one)
{
    const auto name_of = [&one]() -> std::string_view {
        if (!one.sort)
            return "text";
        switch (*one.sort) {
        case sort_of_value::number:
            return "number";
        case sort_of_value::logic:
            return "true or false";
        case sort_of_value::text:
        case sort_of_value::byte_string:
            return "text";
        case sort_of_value::time:
            return "time";
        case sort_of_value::address:
            return "address";
        case sort_of_value::list:
            return "list";
        }
        std::unreachable();
    };
    std::string text{name_of()};
    if (!one.words.empty()) {
        text = "one of";
        std::string_view between = " ";
        for (const std::string_view each : one.words)
            text += std::format("{}{}", std::exchange(between, " | "), each);
    }
    if (one.can_be_absent)
        text += ", can be absent";
    return text;
}

bool has_an_order(const field &one)
{
    return one.sort && *one.sort != sort_of_value::address && *one.sort != sort_of_value::list;
}

// ---- The tools

struct source_of_records {
    std::string_view name;
    std::string_view description;
    const format_of_a_record &(*format)();
    /// `ps --secrets`
    bool can_show_secrets = false;
    bool takes_files = false;
    /// tuql can start it with no other word behind it.
    bool stands_alone_in_sql = true;
};
template <class Record> const format_of_a_record &format_with()
{
    return format_for<Record>();
}
constexpr std::string_view digest_of_files = "the digest of files";
constexpr std::array every_source{
    source_of_records{"b2sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"date", "the time", format_with<records::time>},
    source_of_records{"df", "every mount with its room", format_with<records::mount>},
    source_of_records{"du", "what folders take", format_with<records::usage>, false, true},
    source_of_records{"env", "the variables", format_with<records::variable>, true},
    source_of_records{"find", "every file below a folder", format_with<records::file>, false, true},
    source_of_records{"free", "the memory", format_with<records::memory>},
    source_of_records{"id", "the groups of the user", format_with<records::membership>},
    source_of_records{"ls", "the files of a folder", format_with<records::file>, false, true},
    source_of_records{"lsmod", "the modules of the kernel", format_with<records::kernel_module>},
    source_of_records{"lsof", "the open files", format_with<records::open_file>},
    source_of_records{"lspci", "the devices at PCI", format_with<records::pci_device>},
    source_of_records{"lsusb", "the devices at USB", format_with<records::usb_device>},
    source_of_records{"md5sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"printenv", "the variables", format_with<records::variable>, true, false, false},
    source_of_records{"ps", "every process", format_with<records::process>, true},
    source_of_records{"sha1sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"sha224sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"sha256sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"sha384sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"sha512sum", digest_of_files, format_with<records::digest>, false, true, false},
    source_of_records{"ss", "the sockets", format_with<records::socket>},
    source_of_records{"stat", "one file", format_with<records::file>, false, true, false},
    source_of_records{"top", "every process, and what it takes now", format_with<records::process>, true},
    source_of_records{"uname", "the system", format_with<records::system>},
    source_of_records{"uptime", "the load and the time since the start", format_with<records::load>},
    source_of_records{"vmstat", "the counters of the system", format_with<records::activity>},
    source_of_records{"who", "who is there", format_with<records::login>},
};

/// The tools that read records.
constexpr auto every_reader = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"cut", "only these fields"},
    {"head", "the first records"},
    {"show", "a table for a person"},
    {"shuf", "an order by chance"},
    {"sort", "in the order of a field"},
    {"tac", "from the last to the first"},
    {"tail", "the last records"},
    {"tuql", "a select of SQL"},
    {"uniq", "without what is repeated"},
    {"values", "only the values, for a script"},
    {"wc", "the count of the records"},
    {"where", "only the records that fit"},
});

/// The fields of these come from the original, and nobody knows them before.
constexpr auto every_other_tool = std::to_array<std::pair<std::string_view, std::string_view>>({
    {"findmnt", "the mounts as a tree"},
    {"git", "log and status"},
    {"ip", "the network"},
    {"journalctl", "the journal"},
    {"lsblk", "the block devices"},
    {"lscpu", "the processor"},
    {"systemctl", "the units"},
});

const source_of_records *source_with(std::string_view name)
{
    const auto found = std::ranges::find(every_source, name, &source_of_records::name);
    return found == every_source.end() ? nullptr : std::to_address(found);
}

using words = std::span<const std::string>;
using suggestions = std::vector<suggestion>;

/// The words that a place takes, and nothing where the program does not know the place.
using place = std::optional<suggestions>;

void add_the_fields(suggestions &into, const fields &known, words named = {})
{
    for (const field &each : known)
        if (!std::ranges::contains(named, each.name))
            into.push_back({std::string{each.name}, description_of(each)});
}

/// Follows the words of a condition, or of a whole statement of tuql, to the place behind them.
class place_in_sql
{
  public:
    /// `behind` is what comes through the pipe, where something does.
    place_in_sql(std::optional<fields> behind, bool is_a_statement)
        : fields_{std::move(behind)}, is_a_statement_{is_a_statement}, next_{is_a_statement ? part::start : part::field}
    {
    }

    /// Says whether the word can stand here.
    [[nodiscard]] bool take(std::string_view word)
    {
        const bool is_the_first_comparison = std::exchange(is_the_first_, false);
        switch (next_) {
        case part::start:
            return word == "select" ? goes_to(part::selected) : take_a_clause(word);
        case part::selected:
            return take_a_selected_field(word);
        case part::behind_a_selected:
            return word == "as" ? goes_to(part::other_name) : take_a_clause(word);
        case part::other_name:
            return goes_to(word.ends_with(',') ? part::selected : part::behind_a_selected);
        case part::table: {
            const source_of_records *const source = source_with(word);
            if (source == nullptr)
                return false;
            fields_ = fields_of_the_format(source->format());
            return goes_to(part::behind_a_table);
        }
        case part::behind_a_table:
            // Every other word is an argument of the tool.
            static_cast<void>(take_a_clause(word));
            return true;
        case part::field:
            is_the_first_ = is_the_first_comparison && word == "not" ? false : is_the_first_comparison;
            return word == "not" || take_a_field(word, part::comparison);
        case part::comparison:
            is_the_first_ = is_the_first_comparison;
            return take_a_comparison(word);
        case part::value:
            return goes_to(part::behind_a_condition);
        case part::low:
            return goes_to(part::and_of_between);
        case part::and_of_between:
            return word == "and" && goes_to(part::value);
        case part::list:
            return word.ends_with(',') || goes_to(part::behind_a_condition);
        case part::null:
            return word == "not" || (word == "null" && goes_to(part::behind_a_condition));
        case part::behind_a_condition:
            if (word == "and" || word == "or")
                return goes_to(part::field);
            return take_a_clause(word);
        case part::by_of_a_group:
            return word == "by" && goes_to(part::group);
        case part::by_of_an_order:
            return word == "by" && goes_to(part::order);
        case part::group:
            return take_one_of_a_list(word, part::behind_a_group);
        case part::behind_a_group:
            return take_a_clause(word);
        case part::order:
            return take_one_of_a_list(word, part::behind_an_order);
        case part::behind_an_order:
            if (word == "asc" || word == "desc")
                return true;
            return word == "asc," || word == "desc," ? goes_to(part::order) : take_a_clause(word);
        case part::limit:
            return goes_to(part::end);
        case part::end:
            return false;
        }
        std::unreachable();
    }

    [[nodiscard]] suggestions what_can_stand_here() const
    {
        suggestions made;
        const auto add = [&made](std::string_view word, std::string_view description) {
            made.push_back({std::string{word}, std::string{description}});
        };
        switch (next_) {
        case part::start:
            add("select", "these fields");
            if (fields_)
                add_the_clauses(made);
            break;
        case part::selected:
            if (named_.empty())
                add("all", "every field");
            [[fallthrough]];
        case part::group:
            if (fields_)
                add_the_fields(made, *fields_, named_);
            break;
        case part::order:
            if (fields_)
                add_the_fields(made, *fields_ | std::views::filter(has_an_order) | std::ranges::to<fields>(), named_);
            break;
        case part::behind_a_selected:
            add("as", "another name");
            if (!fields_)
                add("from", "the tool that gives the records");
            else
                add_the_clauses(made);
            break;
        case part::table:
            for (const source_of_records &each : every_source)
                if (each.stands_alone_in_sql)
                    add(each.name, each.description);
            break;
        case part::behind_a_table:
        case part::behind_a_group:
            add_the_clauses(made);
            break;
        case part::field:
            if (fields_)
                add_the_fields(made, *fields_);
            add("not", "the opposite");
            break;
        case part::comparison:
            add_the_comparisons(made);
            break;
        case part::value:
        case part::low:
        case part::list:
            add_the_values(made);
            break;
        case part::and_of_between:
            add("and", "the greater value");
            break;
        case part::null:
            add("null", "the record does not have the field");
            add("not", "the record has the field: is not null");
            break;
        case part::behind_a_condition:
            if (is_whole_)
                break;
            add("and", "both");
            add("or", "one of the two");
            add_the_clauses(made);
            break;
        case part::by_of_a_group:
        case part::by_of_an_order:
            add("by", "a field");
            break;
        case part::behind_an_order:
            add("desc", "the greatest first");
            add("asc", "the least first");
            add_the_clauses(made);
            break;
        case part::other_name:
        case part::limit:
        case part::end:
            break;
        }
        return made;
    }

    /// The names of the fields that leave the statement, where each one is plain.
    [[nodiscard]] std::optional<fields> what_leaves() const
    {
        if (!has_a_select_)
            return fields_;
        return std::nullopt;
    }

  private:
    enum class part : std::uint8_t {
        start,
        selected,
        behind_a_selected,
        other_name,
        table,
        behind_a_table,
        field,
        comparison,
        value,
        low,
        and_of_between,
        list,
        null,
        behind_a_condition,
        by_of_a_group,
        group,
        behind_a_group,
        by_of_an_order,
        order,
        behind_an_order,
        limit,
        end
    };
    /// The clauses of a statement stand in this order.
    enum class clause : std::uint8_t { none, from, where, group, order, limit };
    struct clause_with_a_word {
        clause which;
        std::string_view word;
        std::string_view description;
        part behind;
    };
    static constexpr std::array every_clause{
        clause_with_a_word{clause::from, "from", "the tool that gives the records", part::table},
        clause_with_a_word{clause::where, "where", "only the records that fit", part::field},
        clause_with_a_word{clause::group, "group", "one row for each value: group by", part::by_of_a_group},
        clause_with_a_word{clause::order, "order", "the order of the rows: order by", part::by_of_an_order},
        clause_with_a_word{clause::limit, "limit", "the greatest count of rows", part::limit},
    };

    bool goes_to(part next)
    {
        has_a_select_ = has_a_select_ || next == part::selected;
        // Two fields of an answer cannot have one name.
        if (next != part::selected && next != part::group && next != part::order)
            named_.clear();
        next_ = next;
        return true;
    }
    [[nodiscard]] bool can_stand_now(const clause_with_a_word &one) const
    {
        // The records of the pipe have no `from`. Without them, everything else comes behind it.
        return is_a_statement_ && one.which > last_ && (one.which == clause::from) != fields_.has_value();
    }
    bool take_a_clause(std::string_view word)
    {
        const auto found = std::ranges::find(every_clause, word, &clause_with_a_word::word);
        if (found == every_clause.end() || !can_stand_now(*found))
            return false;
        last_ = found->which;
        return goes_to(found->behind);
    }
    void add_the_clauses(suggestions &into) const
    {
        for (const clause_with_a_word &each : every_clause)
            if (can_stand_now(each))
                into.push_back({std::string{each.word}, std::string{each.description}});
    }

    bool take_a_field(std::string_view name, part behind)
    {
        if (!fields_)
            return false;
        const auto found = std::ranges::find(*fields_, name, &field::name);
        if (found == fields_->end())
            return false;
        now_ = *found;
        return goes_to(behind);
    }
    /// The field can have the comma of a list behind it.
    bool take_one_of_a_list(std::string_view name, part behind)
    {
        if (!name.ends_with(','))
            return take_a_field(name, behind);
        name.remove_suffix(1);
        named_.emplace_back(name);
        return take_a_field(name, next_);
    }
    /// Where the table comes later, nobody knows the fields yet.
    bool take_a_selected_field(std::string_view word)
    {
        if (!fields_ || word == "all" || word == "*")
            return goes_to(word.ends_with(',') ? part::selected : part::behind_a_selected);
        return take_one_of_a_list(word, part::behind_a_selected);
    }

    [[nodiscard]] bool can_be_a_part() const
    {
        return !is_a_statement_ && is_the_first_ && now_.words.empty() &&
               (now_.sort == sort_of_value::text || now_.sort == sort_of_value::byte_string);
    }
    bool take_a_comparison(std::string_view word)
    {
        if (word == "is")
            return goes_to(part::null);
        if (word == "in")
            return goes_to(part::list);
        if (word == "between")
            return goes_to(part::low);
        is_whole_ = word == "has";
        return (!is_whole_ || can_be_a_part()) && goes_to(part::value);
    }
    void add_the_comparisons(suggestions &into) const
    {
        const auto add = [&into](std::string_view word, std::string_view description) {
            into.push_back({std::string{word}, std::string{description}});
        };
        if (now_.sort && *now_.sort != sort_of_value::list) {
            add("eq", "equal to");
            add("ne", "not equal to");
        }
        if (now_.sort == sort_of_value::address)
            add("like", "in a network such as 192.0.2.0/24");
        if (has_an_order(now_) && now_.words.empty() && now_.sort != sort_of_value::logic) {
            add("lt", "less than");
            add("le", "less than or equal to");
            add("gt", "greater than");
            add("ge", "greater than or equal to");
            add("between", "between two values: between 5 and 9");
        }
        if (has_an_order(now_) && now_.sort != sort_of_value::logic)
            add("in", "one of a list: in a, b, c");
        if (now_.sort == sort_of_value::text || now_.sort == sort_of_value::byte_string) {
            add("like", "a pattern with % and _");
            if (can_be_a_part())
                add("has", "holds this part, and nothing comes behind it");
        }
        if (now_.can_be_absent)
            add("is", "is null, or is not null");
    }
    void add_the_values(suggestions &into) const
    {
        for (const std::string_view each : now_.words)
            // A comma ends a value of `in`.
            if (next_ != part::list || !each.contains(','))
                into.push_back({std::string{each}, std::string{now_.name}});
        if (now_.sort != sort_of_value::logic)
            return;
        // A statement of SQL has numbers for them.
        into.push_back({is_a_statement_ ? "1" : "true", is_a_statement_ ? "true" : std::string{now_.name}});
        into.push_back({is_a_statement_ ? "0" : "false", is_a_statement_ ? "false" : std::string{now_.name}});
    }

    std::optional<fields> fields_;
    bool is_a_statement_;
    part next_;
    clause last_ = clause::none;
    field now_{};
    bool is_the_first_ = true;
    bool is_whole_ = false;
    bool has_a_select_ = false;
    /// The fields of the list at the cursor, each with a comma behind it.
    std::vector<std::string> named_;
};

bool is_an_option(std::string_view word)
{
    // `ls` has it from an alias.
    return word.starts_with('-') && word != "--color=auto";
}

/// The fields that leave a source. An option that only the original knows gives text.
std::optional<fields> what_a_source_gives(const source_of_records &source, words given)
{
    const auto fits = [&source](std::string_view word) {
        return is_an_option(word) ? source.can_show_secrets && word == "--secrets" : source.takes_files;
    };
    if (!std::ranges::all_of(given, fits))
        return std::nullopt;
    return fields_of_the_format(source.format());
}

std::optional<fields> what_leaves(const command &from, std::optional<fields> behind)
{
    const std::string_view name = from.words.front();
    const words given = words{from.words}.subspan(1);
    if (const source_of_records *const source = source_with(name))
        return what_a_source_gives(*source, given);
    if (name == "wc") {
        if (std::ranges::any_of(given, is_an_option))
            return std::nullopt;
        return fields_of_the_format(given.empty() ? format_for<records::count_of_records>()
                                                  : format_for<records::count_of_a_file>());
    }
    if (name == "tuql") {
        place_in_sql end{std::move(behind), true};
        if (!std::ranges::all_of(given, [&end](std::string_view word) { return end.take(word); }))
            return std::nullopt;
        return end.what_leaves();
    }
    if (!behind || name == "show" || name == "values" ||
        !std::ranges::contains(every_reader, name, &std::pair<std::string_view, std::string_view>::first))
        return std::nullopt;
    if (name != "cut")
        return behind;
    fields kept;
    for (const std::string_view each : given) {
        const auto found = std::ranges::find(*behind, each, &field::name);
        if (found == behind->end())
            return std::nullopt;
        if (!std::ranges::contains(kept, each, &field::name))
            kept.push_back(*found);
    }
    return kept;
}

place place_behind(const command &from, const std::optional<fields> &behind)
{
    const std::string_view name = from.words.front();
    const words given = words{from.words}.subspan(1);
    if (const source_of_records *const source = source_with(name)) {
        if (source->can_show_secrets && given.empty())
            return suggestions{{"--secrets", "shows the values of passwords and keys"}};
        return std::nullopt;
    }
    if (name == "tuql" || (name == "where" && behind)) {
        place_in_sql end{behind, name == "tuql"};
        for (const std::string_view word : given)
            if (!end.take(word))
                return std::nullopt;
        return end.what_can_stand_here();
    }
    if (!behind)
        return std::nullopt;
    suggestions made;
    if (name == "tac" || name == "shuf")
        return made;
    if (name == "head" || name == "tail") {
        if (given.empty())
            made.push_back({"-n", "the count of the records"});
        return made;
    }
    if (name == "sort") {
        const bool is_reversed = !given.empty() && given.front() == "-r";
        if (given.empty())
            made.push_back({"-r", "the greatest first"});
        if (given.empty() || (is_reversed && given.size() == 1))
            add_the_fields(made, *behind | std::views::filter(has_an_order) | std::ranges::to<fields>());
        return made;
    }
    if (name != "cut" && name != "uniq" && name != "values" && name != "show")
        return std::nullopt;
    if (std::ranges::any_of(given, is_an_option))
        return made;
    add_the_fields(made, *behind, given);
    if (name == "show" && given.empty()) {
        made.push_back({"--all", "every field"});
        made.push_back({"--raw", "the records as they are, as text"});
    }
    return made;
}

/// A command of the line, without the variables and the name of this program before it.
struct stage {
    command what;
    bool is_with_our_program = false;
    /// `TYPED_PIPE=cbor` or our program stands before it.
    bool has_the_switch = false;
};

/// Nothing, where the switch before the command turns the types off.
std::optional<stage> stage_of(command given)
{
    stage made{std::move(given)};
    std::vector<std::string> &all = made.what.words;
    while (!all.empty() && sets_a_variable(all.front())) {
        if (all.front().starts_with("TYPED_PIPE=")) {
            made.has_the_switch = all.front() == "TYPED_PIPE=cbor" || all.front() == "TYPED_PIPE=edn";
            if (!made.has_the_switch)
                return std::nullopt;
        }
        all.erase(all.begin());
    }
    if (!all.empty() && std::filesystem::path{all.front()}.filename() == PROGRAM_NAME) {
        made.is_with_our_program = true;
        made.has_the_switch = true;
        all.erase(all.begin());
    }
    return made;
}

/// Without the switch, a filter with the name of a file is the GNU tool.
void remove_the_names_of_files(suggestions &from)
{
    std::erase_if(from, [](const suggestion &each) {
        std::error_code ignored;
        return std::filesystem::exists(each.word, ignored);
    });
}

} // namespace

std::optional<std::vector<suggestion>> suggestions_for(std::string_view shell, std::string_view asked,
                                                       bool is_switched_on)
{
    const std::size_t end_of_the_names = asked.find('\n');
    if ((shell != "zsh" && shell != "fish") || end_of_the_names == std::string_view::npos)
        return std::nullopt;
    const std::string names = std::format(" {} ", asked.substr(0, end_of_the_names));
    const auto is_a_link_to_us = [&names](std::string_view tool) { return names.contains(std::format(" {} ", tool)); };
    std::string_view line = asked.substr(end_of_the_names + 1);
    // `commandline` of fish puts the end of a line behind the text.
    if (shell == "fish" && line.ends_with('\n'))
        line.remove_suffix(1);
    std::optional<line_of_a_shell> read = reader_of_a_line{line, shell == "fish"}.read();
    if (!read)
        return std::nullopt;

    std::optional<fields> behind;
    bool is_the_first = true;
    for (command &each : read->pipeline) {
        const bool is_the_last = &each == &read->pipeline.back();
        const std::optional<stage> made = stage_of(std::move(each));
        if (!made)
            return std::nullopt;
        const std::vector<std::string> &all = made->what.words;
        if (all.empty()) {
            if (!is_the_last || (is_the_first && !made->is_with_our_program))
                return std::nullopt;
            suggestions found;
            const auto add = [&](std::string_view name, std::string_view description) {
                if (made->is_with_our_program || is_a_link_to_us(name))
                    found.push_back({std::string{name}, std::string{description}});
            };
            if (is_the_first) {
                for (const source_of_records &source : every_source)
                    add(source.name, source.description);
                for (const auto &[name, description] : every_other_tool)
                    add(name, description);
                add("completion", "the script for the Tab key of a shell");
            }
            for (const auto &[name, description] : every_reader)
                add(name, description);
            if (!made->is_with_our_program)
                found.push_back({PROGRAM_NAME, "the tools for records"});
            return found;
        }
        if (made->is_with_our_program && is_the_last && all.front() == "completion") {
            suggestions found;
            if (all.size() == 1)
                for (const std::string_view known : {"fish", "zsh"})
                    found.push_back({std::string{known}, "a shell"});
            return found;
        }
        if (!made->is_with_our_program && !is_a_link_to_us(all.front()))
            return std::nullopt;
        // The first command says for the whole pipeline whether it is typed. tuql can start its sources itself.
        const bool is_on = is_switched_on || made->has_the_switch;
        if (is_the_first && !is_on && all.front() != "tuql")
            return std::nullopt;
        if (is_the_last) {
            place found = place_behind(made->what, behind);
            if (found && !is_on && all.front() != "tuql" && all.front() != "where" && all.front() != "show" &&
                all.front() != "values")
                remove_the_names_of_files(*found);
            return found;
        }
        behind = what_leaves(made->what, std::move(behind));
        if (!behind)
            return std::nullopt;
        is_the_first = false;
    }
    return std::nullopt;
}

std::string script_for(std::string_view shell, std::string_view program)
{
    const std::string_view *const script = shell == "zsh" ? &script_of_zsh : shell == "fish" ? &script_of_fish : nullptr;
    if (script == nullptr)
        return {};
    std::string path;
    for (const char each : program)
        if (each == '\'')
            path += "'\\''";
        else
            path += each;
    std::string tools;
    // fish takes two milliseconds for each tool that it registers, so the ones with nothing to say stay out.
    std::string tools_with_an_answer;
    for (const source_of_records &each : every_source) {
        tools += std::format("{} ", each.name);
        if (each.can_show_secrets)
            tools_with_an_answer += std::format("{} ", each.name);
    }
    for (const auto &[name, description] : every_reader) {
        tools += std::format("{} ", name);
        tools_with_an_answer += std::format("{} ", name);
    }
    std::string made{*script};
    for (const auto &[mark, text] : {std::pair<std::string_view, const std::string &>{"@TOOLS@", tools}, {"@ANSWERED@", tools_with_an_answer}, {"@PROGRAM@", path}})
        made.replace(made.find(mark), mark.size(), text);
    return made;
}

} // namespace typed
