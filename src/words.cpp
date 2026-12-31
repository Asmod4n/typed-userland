#include "words.hpp"

#include "source.hpp"

#include <algorithm>
#include <array>
#include <bit>
#include <format>
#include <locale>
#include <ranges>
#include <stdexcept>

namespace typed
{
namespace
{

struct comparison_in_a_shell {
    std::string_view word;
    std::string_view in_sql;
};
/// `>` belongs to the shell, so `gt` and the `-gt` of `test` stand for it.
constexpr auto comparisons = std::to_array<comparison_in_a_shell>(
    {{"=", "="},   {"==", "="},   {"eq", "="},      {"-eq", "="},    {"!=", "<>"}, {"<>", "<>"},
     {"ne", "<>"}, {"-ne", "<>"}, {"<", "<"},       {"lt", "<"},     {"-lt", "<"}, {"<=", "<="},
     {"le", "<="}, {"-le", "<="}, {">", ">"},       {"gt", ">"},     {"-gt", ">"}, {">=", ">="},
     {"ge", ">="}, {"-ge", ">="}, {"like", "like"}, {"glob", "glob"}});

/// What gives a statement its structure. Every other word is the name of a field, or a value where one has to stand.
constexpr auto words_of_the_language = std::to_array<std::string_view>(
    {"select", "distinct", "as",    "from",  "where", "order", "by",   "asc",  "desc",  "having", "and",
     "or",     "not",      "is",    "union", "nulls", "first", "last", "case", "when",  "then",   "else",
     "end",    "join",     "left",  "inner", "cross", "on",    "with", "collate"});
constexpr auto constants = std::to_array<std::string_view>({"null", "true", "false"});

template <std::size_t N> bool is_one_of(const std::array<std::string_view, N> &all, std::string_view word)
{
    return std::ranges::any_of(all, [word](std::string_view each) { return is_the_word(word, each); });
}

/// The words that end a table, where the last one is not a part of its command.
constexpr auto words_behind_a_table = std::to_array<std::string_view>(
    {"as", "join", "left", "inner", "cross", "on", "where", "group", "order", "having", "limit"});

class translator
{
  public:
    explicit translator(std::span<const std::string_view> given) : rest_{given} {}

    sql_with_values statement()
    {
        while (!rest_.empty()) {
            const std::string_view word = take();
            const bool names_a_field = is_the_word(word, "group") && (rest_.empty() || !is_the_word(rest_.front(), "by"));
            if (names_a_field) {
                other(word);
            } else if (is_the_word(word, "group")) {
                add("group by");
                static_cast<void>(take());
                is_a_condition_ = false;
            } else if (is_the_word(word, "from") || is_the_word(word, "join")) {
                add(word);
                table();
                values_are_fields_ = false;
                is_a_condition_ = false;
            } else if (is_the_word(word, "all") && !is_a_condition_) {
                add("*");
            } else {
                if (std::ranges::any_of(words_behind_a_table,
                                        [word](std::string_view each) { return is_the_word(word, each); }))
                    is_a_condition_ = false;
                if (is_the_word(word, "limit")) {
                    add(word);
                    count(take());
                    // Everywhere else, offset is the name of a field.
                    if (!rest_.empty() && is_the_word(rest_.front(), "offset")) {
                        add(take());
                        count(take());
                    }
                    continue;
                }
                if (is_the_word(word, "on") || is_the_word(word, "where") || is_the_word(word, "having")) {
                    is_a_condition_ = true;
                    values_are_fields_ = is_the_word(word, "on");
                }
                other(word);
            }
        }
        return std::move(made_);
    }
    sql_with_values condition()
    {
        is_a_condition_ = true;
        while (!rest_.empty())
            other(take());
        return std::move(made_);
    }

  private:
    std::string_view take()
    {
        if (rest_.empty())
            throw std::invalid_argument{std::format("something is missing behind {:?}", made_.text)};
        const std::string_view word = rest_.front();
        rest_ = rest_.subspan(1);
        return word;
    }
    void add(std::string_view text)
    {
        if (!made_.text.empty())
            made_.text += ' ';
        made_.text += text;
    }

    void other(std::string_view word)
    {
        if (is_a_condition_) {
            const auto found = std::ranges::find_if(comparisons, [word](const comparison_in_a_shell &each) {
                return is_the_word(word, each.word);
            });
            if (found != comparisons.end()) {
                add(found->in_sql);
                if (values_are_fields_)
                    name(take());
                else
                    value(take());
                return;
            }
            if (is_the_word(word, "between")) {
                add(word);
                value(take());
                if (!is_the_word(take(), "and"))
                    throw std::invalid_argument{"between takes two values with and: between 5 and 9"};
                add("and");
                value(take());
                return;
            }
            if (is_the_word(word, "in"))
                return list();
        }
        // `is null`, `is not true`
        const bool can_be_a_constant = is_a_condition_ && is_behind_is_;
        is_behind_is_ = is_the_word(word, "is") || (is_behind_is_ && is_the_word(word, "not"));
        if (is_one_of(words_of_the_language, word) || (can_be_a_constant && is_one_of(constants, word)))
            return add(word);
        name(word);
    }

    /// The number behind `limit` and `offset`, and nothing else.
    void count(std::string_view word)
    {
        if (word.empty() || !std::ranges::all_of(word, [](char each) { return std::isdigit(each, std::locale::classic()); }))
            throw std::invalid_argument{std::format("{:?} is no number of records", word)};
        add(word);
    }

    /// One name, which can be a path and can have the comma of a list behind it. It goes to SQLite in double quotes,
    /// and there it is the name of a field, whatever is in it: no value, no operator and no other SQL. The shell
    /// takes the quotes of the person away, so they come from here, and every shell gives the same.
    void name(std::string_view word)
    {
        const auto cannot_be_in_a_name = [](char each) {
            return std::string_view{" \t\n\"'()"}.contains(each);
        };
        const auto is_empty = [](const auto &part) { return part.empty(); };
        const bool has_a_comma = word.ends_with(',');
        const std::string_view all = word.substr(0, word.size() - (has_a_comma ? 1U : 0U));
        std::string made;
        for (const auto &one : all | std::views::split(',')) {
            if (is_empty(one) || std::ranges::any_of(one | std::views::split('.'), is_empty) ||
                std::ranges::any_of(one, cannot_be_in_a_name))
                throw std::invalid_argument{std::format("{:?} is no name. A value stands behind a comparison, "
                                                        "and all other SQL goes in as one text in quotes",
                                                        word)};
            for (const auto &part : one | std::views::split('.'))
                made += (made.empty() || made.ends_with(',') ? "" : ".") + in_quotes(std::string_view{part}, '"');
            made += ',';
        }
        if (made.empty())
            throw std::invalid_argument{"an empty text is no name of a field"};
        if (!has_a_comma)
            made.pop_back();
        add(made);
    }
    void value(std::string_view held)
    {
        std::string parameter = std::format(":{}", made_.values.size());
        add(parameter);
        made_.values.emplace_back(std::move(parameter), held);
    }
    /// `in a, b, c`
    void list()
    {
        add("in (");
        while (true) {
            const std::string_view word = take();
            const bool has_a_comma = word.ends_with(',');
            const std::string_view held = word.substr(0, word.size() - (has_a_comma ? 1U : 0U));
            if (held.contains(','))
                throw std::invalid_argument{
                    std::format("a blank stands behind each comma of in, not {}", word)};
            value(held);
            if (!has_a_comma)
                break;
            made_.text += ',';
        }
        add(")");
    }

    /// The command of a table is every word up to the next one of SQL: `from git log -n 20 where ...`. The
    /// name of the tool names the table, where nothing else does.
    void table()
    {
        const std::string tool{take()};
        std::vector<std::string> command{tool};
        while (!rest_.empty() && std::ranges::none_of(words_behind_a_table, [this](std::string_view each) {
            return is_the_word(rest_.front(), each);
        }))
            command.emplace_back(take());
        const bool has_arguments = command.size() > 1;
        // The input is no command.
        add(!has_arguments && tool == name_of_the_input
                ? tool
                : std::format("run({})", in_quotes(text_of_a_command(command), '\'')));
        if (has_arguments && (rest_.empty() || !is_the_word(rest_.front(), "as"))) {
            add("as");
            name(tool);
        }
    }

    std::span<const std::string_view> rest_;
    sql_with_values made_;
    bool is_behind_is_ = false;
    bool is_a_condition_ = false;
    bool values_are_fields_ = false;
};

} // namespace

std::optional<sql_with_values> sql_in_one_text(std::span<const std::string_view> given)
{
    constexpr std::string_view command = ".param";
    constexpr std::string_view what = "set";
    constexpr std::size_t words_of_a_setting = 4;
    if (given.empty() || (given.size() > 1 && given.front() != command))
        return std::nullopt;
    sql_with_values made;
    const auto take = [&given] {
        const std::string_view first = given.front();
        given = given.subspan(1);
        return first;
    };
    while (given.front() == command) {
        // The SQL stands behind the last one.
        if (given.size() <= words_of_a_setting || given.subspan(1).front() != what)
            throw std::invalid_argument{"use: .param set :name VALUE \"user = :name\""};
        given = given.subspan(2);
        const std::string_view name = take();
        if (std::ranges::contains(made.values, name, &parameter::name))
            throw std::invalid_argument{std::format("{} has two values", name)};
        made.values.emplace_back(std::string{name}, take());
    }
    if (given.size() > 1)
        throw std::invalid_argument{"behind .param set :name VALUE stands the SQL, as one text in quotes"};
    made.text = given.front();
    return made;
}

bool is_the_word(std::string_view given, std::string_view word)
{
    const auto small = [](char each) { return std::tolower(each, std::locale::classic()); };
    return std::ranges::equal(given, word, {}, small);
}

bool starts_with_a_select(std::string_view word)
{
    return is_the_word(word, "select") || is_the_word(word, "with");
}

bool starts_behind_the_select(std::string_view word)
{
    constexpr auto known = std::to_array<std::string_view>({"from", "where", "order", "limit"});
    return std::ranges::any_of(known, [word](std::string_view each) { return is_the_word(word, each); });
}

sql_with_values sql_from_words(std::span<const std::string_view> given, words of)
{
    translator work{given};
    return of == words::of_a_statement ? work.statement() : work.condition();
}

} // namespace typed
