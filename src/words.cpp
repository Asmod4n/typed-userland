#include "words.hpp"

#include "source.hpp"

#include <algorithm>
#include <array>
#include <concepts>
#include <format>
#include <locale>
#include <ranges>
#include <stdexcept>

namespace typed
{
namespace
{

struct comparison {
    std::string_view word;
    std::string_view in_sql;
};
/// `>` belongs to the shell, so `GT` stands for it.
constexpr auto comparisons = std::to_array<comparison>({{"EQ", "="},
                                                        {"NE", "<>"},
                                                        {"LT", "<"},
                                                        {"LE", "<="},
                                                        {"GT", ">"},
                                                        {"GE", ">="},
                                                        {"LIKE", "like"},
                                                        {"HAS", "like"},
                                                        {"STARTS", "like"},
                                                        {"ENDS", "like"}});
constexpr auto other_tests = std::to_array<std::string_view>({"BETWEEN", "IS"});
/// What gives a statement its structure, beside the comparisons. Each other word is a field, or a value where one has to
/// stand.
constexpr auto words_of_the_language = std::to_array<std::string_view>(
    {"SELECT", "DISTINCT", "ALL", "AS", "FROM", "JOIN", "LEFT", "INNER", "CROSS", "ON", "WHERE", "ORDER", "BY", "ASC", "DESC",
     "LIMIT", "OFFSET", "AND", "OR", "NOT", "NULL"});

/// The words that end a table, where the last one is not a part of its command.
constexpr auto words_behind_a_table =
    std::to_array<std::string_view>({"AS", "JOIN", "LEFT", "INNER", "CROSS", "ON", "WHERE", "ORDER", "LIMIT"});

bool is_a_test(std::string_view word)
{
    return std::ranges::contains(comparisons, word, &comparison::word) || std::ranges::contains(other_tests, word);
}
/// Each place says what can stand there, so a word is a value, a field or a part of the language because of its place. A
/// value never becomes one of the other two.
class translator
{
  public:
    translator(std::span<const std::string_view> given, words of)
        : rest_{given}, names_can_have_a_table_{of == words::of_a_statement}
    {
    }

    sql_with_values statement()
    {
        one_select();
        expect_the_end();
        return std::move(made_);
    }
    sql_with_values only_a_condition()
    {
        condition(operand::is_a_value);
        expect_the_end();
        return std::move(made_);
    }

  private:
    enum class operand : std::uint8_t { is_a_value, is_a_field };

    [[nodiscard]] bool stands_next(std::string_view word) const { return !rest_.empty() && rest_.front() == word; }
    [[nodiscard]] bool a_field_stands_next() const { return !rest_.empty() && !is_a_word_of_the_language(rest_.front()); }
    std::string_view take()
    {
        if (rest_.empty())
            throw std::invalid_argument{last_.empty() ? std::string{"a condition is missing"}
                                                      : std::format("something is missing behind {:?}", last_)};
        last_ = rest_.front();
        rest_ = rest_.subspan(1);
        return last_;
    }
    bool take_if(std::string_view word)
    {
        const bool stands_here = stands_next(word);
        if (stands_here)
            static_cast<void>(take());
        return stands_here;
    }
    void expect(std::string_view word)
    {
        if (!take_if(word))
            throw std::invalid_argument{rest_.empty() ? std::format("{} is missing behind {:?}", word, last_)
                                                      : what_is_wrong_with(rest_.front())};
    }
    void expect_the_end() const
    {
        if (!rest_.empty())
            throw std::invalid_argument{what_is_wrong_with(rest_.front())};
    }
    /// The word stands where a word of the language has to stand.
    [[nodiscard]] std::string what_is_wrong_with(std::string_view word) const
    {
        const auto is_it = [word](std::string_view each) { return is_the_word(word, each); };
        for (const comparison &each : comparisons)
            if (is_it(each.word) || word == each.in_sql || (word.starts_with('-') && is_the_word(word.substr(1), each.word)))
                return std::format("write {} and not {}: the words of the language are in capitals", each.word, word);
        for (const std::string_view each : other_tests)
            if (is_it(each) && word != each)
                return std::format("write {} and not {}: the words of the language are in capitals", each, word);
        for (const std::string_view each : words_of_the_language)
            if (is_it(each) && word != each)
                return std::format("write {} and not {}: the words of the language are in capitals", each, word);
        if (is_it("IN"))
            return "for one of several values write: user EQ root OR EQ daemon";
        if (last_.empty())
            return std::format("{:?} starts no statement: SELECT name FROM ps does, or SQL as one text with nothing behind it", word);
        return std::format("{:?} cannot stand behind {:?}", word, last_);
    }

    void add(std::string_view text)
    {
        if (!made_.text.empty())
            made_.text += ' ';
        made_.text += text;
    }

    void one_select()
    {
        const bool has_a_select = take_if("SELECT");
        if (has_a_select) {
            add("select");
            if (take_if("DISTINCT"))
                add("distinct");
            if (take_if("ALL"))
                add("*");
            else
                list([this] {
                    field();
                    if (take_if("AS")) {
                        add("as");
                        name(without_the_mark(take()));
                    }
                });
        }
        if (take_if("FROM")) {
            add("from");
            tables();
        }
        if (take_if("WHERE")) {
            add("where");
            condition(operand::is_a_value);
        }
        if (take_if("ORDER")) {
            expect("BY");
            add("order by");
            list([this] {
                field();
                if (take_if("DESC"))
                    add("desc");
                else if (take_if("ASC"))
                    add("asc");
            });
        }
        if (take_if("LIMIT")) {
            add("limit");
            count(take());
            if (take_if("OFFSET")) {
                add("offset");
                count(take());
            }
        }
    }

    /// One or more, with nothing but a blank between them.
    void list(const std::invocable auto &one)
    {
        one();
        while (a_field_stands_next()) {
            made_.text += ',';
            one();
        }
    }

    void tables()
    {
        table();
        while (true) {
            if (take_if("LEFT"))
                add("left");
            else if (take_if("INNER"))
                add("inner");
            else if (take_if("CROSS"))
                add("cross");
            else if (!stands_next("JOIN"))
                return;
            expect("JOIN");
            add("join");
            table();
            if (take_if("ON")) {
                add("on");
                condition(operand::is_a_field);
            }
        }
    }

    /// The command of a table is every word up to the next one of the language: `FROM git log -n 20 WHERE ...`. The
    /// name of the tool names the table, where nothing else does.
    void table()
    {
        const std::string tool{take()};
        if (names_a_list(tool))
            return list_of_the_input(tool);
        std::vector<std::string> command{tool};
        while (!rest_.empty() && !std::ranges::contains(words_behind_a_table, rest_.front()))
            command.emplace_back(without_the_mark(take()));
        const bool has_arguments = command.size() > 1;
        // The input is no command.
        add(!has_arguments && tool == name_of_the_input
                ? tool
                : std::format("run({})", in_quotes(text_of_a_command(command), '\'')));
        if (take_if("AS")) {
            add("as");
            name(without_the_mark(take()));
        } else if (has_arguments) {
            add("as");
            name(tool);
        }
    }

    /// Its last key names the table, where nothing else does.
    void list_of_the_input(std::string_view path)
    {
        expect_a_name(path);
        add(in_quotes(path, '"'));
        add("as");
        const std::string_view last = path.substr(path.rfind('.') + 1);
        name(take_if("AS") ? without_the_mark(take()) : last.substr(0, last.find('[')));
    }

    /// AND and OR side by side need brackets, and nobody has to know which one comes first.
    std::string_view take_the_same(std::string_view before)
    {
        const std::string_view word = take();
        if (!before.empty() && before != word)
            throw std::invalid_argument{"AND and OR stand side by side, and nothing says which one comes first. Put one part "
                                        "into a tool of its own: where size GT 5 OR links GT 5 | where user EQ root"};
        return word;
    }

    void condition(operand right)
    {
        term(right);
        std::string_view between;
        while (stands_next("AND") || stands_next("OR")) {
            between = take_the_same(between);
            add(between == "AND" ? "and" : "or");
            term(right);
        }
    }

    /// `user EQ root OR EQ daemon`: a test with no field of its own belongs to the field before it, and so to nothing else.
    void term(operand right)
    {
        if (take_if("NOT"))
            add("not");
        add("(");
        const std::string_view one = take_the_field();
        name(one);
        std::string_view test_before = rest_.empty() ? std::string_view{} : rest_.front();
        test(right);
        std::string_view between;
        while (rest_.size() > 1 && (stands_next("AND") || stands_next("OR")) && is_a_test(rest_.subspan(1).front())) {
            between = take_the_same(between);
            add(between == "AND" ? "and" : "or");
            const std::string_view now = rest_.front();
            if (test_before == now && ((between == "OR" && now == "NE") || (between == "AND" && now == "EQ")))
                throw std::invalid_argument{now == "NE" ? "one of NE a OR NE b is always true: write NE a AND NE b"
                                                        : "EQ a AND EQ b is never true: write EQ a OR EQ b"};
            test_before = now;
            name(one);
            test(right);
        }
        add(")");
    }

    void test(operand right)
    {
        if (take_if("BETWEEN")) {
            add("between");
            value(take_the_value());
            expect("AND");
            add("and");
            value(take_the_value());
            return;
        }
        if (take_if("IS")) {
            add(take_if("NOT") ? "is not" : "is");
            if (!take_if("NULL"))
                throw std::invalid_argument{"behind IS stands NULL or NOT NULL, and every value stands behind EQ"};
            add("null");
            return;
        }
        const auto found = std::ranges::find_if(comparisons, [this](const comparison &each) { return stands_next(each.word); });
        if (found == comparisons.end())
            throw std::invalid_argument{rest_.empty() ? std::format("a comparison is missing behind {:?}", last_)
                                                      : what_is_wrong_with(rest_.front())};
        static_cast<void>(take());
        add(found->in_sql);
        if (right == operand::is_a_field)
            return name(without_the_mark(take()));
        const std::string held = take_the_value();
        value(pattern_for(found->word, held).value_or(held));
    }

    /// The number behind `LIMIT` and `OFFSET`, and nothing else.
    void count(std::string_view word)
    {
        if (word.empty() || !std::ranges::all_of(word, [](char each) { return std::isdigit(each, std::locale::classic()); }))
            throw std::invalid_argument{std::format("{:?} is no number of records", word)};
        add(word);
    }

    std::string take_the_value()
    {
        const std::string_view held = take();
        expect_no_mark_before(held);
        return std::string{held};
    }

    std::string_view take_the_field()
    {
        const std::string_view word = take();
        if (is_a_word_of_the_language(word))
            throw std::invalid_argument{std::format("{0} stands where the name of a field has to stand. A field "
                                                    "with this name is ,{0}",
                                                    word)};
        return without_the_mark(word);
    }
    void field() { name(take_the_field()); }

    /// One name, which can be a path. It goes to SQLite in double quotes, and there it is the name of a field, whatever is
    /// in it: no value, no operator and no other SQL. The shell takes the quotes of the person away, so they come from
    /// here, and every shell gives the same.
    void name(std::string_view word)
    {
        expect_a_name(word);
        // A condition knows no table, so the whole word is the path to one field.
        if (!names_can_have_a_table_)
            return add(in_quotes(word, '"'));
        add(word | std::views::split('.') |
            std::views::transform([](const auto &part) { return in_quotes(std::string_view{part}, '"'); }) |
            std::views::join_with('.') | std::ranges::to<std::string>());
    }
    static void expect_a_name(std::string_view word)
    {
        const auto cannot_be_in_a_name = [](char each) { return std::string_view{" \t\n\"'(),"}.contains(each); };
        const auto is_empty = [](const auto &part) { return part.empty(); };
        if (word.ends_with(','))
            throw std::invalid_argument{std::format("only a blank stands behind a field, and no comma: {}", word)};
        if (word.empty() || std::ranges::any_of(word | std::views::split('.'), is_empty) ||
            std::ranges::any_of(word, cannot_be_in_a_name))
            throw std::invalid_argument{std::format("{:?} is no name of a field. A value stands behind a comparison, and "
                                                    "all other SQL goes in as one text in quotes",
                                                    word)};
    }
    void value(std::string held)
    {
        std::string parameter = std::format(":{}", made_.values.size());
        add(parameter);
        made_.values.emplace_back(std::move(parameter), std::move(held));
    }

    std::span<const std::string_view> rest_;
    /// The word before the next one, for a message.
    std::string_view last_;
    sql_with_values made_;
    bool names_can_have_a_table_;
};

} // namespace

std::optional<std::string> pattern_for(std::string_view comparison, std::string_view part)
{
    const bool has_a_start = comparison == "STARTS";
    const bool has_an_end = comparison == "ENDS";
    if (!has_a_start && !has_an_end && comparison != "HAS")
        return std::nullopt;
    // A variable that is empty by mistake would let every record pass.
    if (part.empty())
        throw std::invalid_argument{std::format("the value of {} is empty", comparison)};
    std::string made = has_a_start ? "" : "%";
    for (const char each : part) {
        if (std::string_view{"%_\\"}.contains(each))
            made += '\\';
        made += each;
    }
    if (!has_an_end)
        made += '%';
    return made;
}

bool is_a_word_of_the_language(std::string_view word)
{
    return is_a_test(word) || std::ranges::contains(words_of_the_language, word);
}

bool names_a_list(std::string_view table)
{
    return table.contains('.') && !table.contains(' ');
}

std::string_view without_the_mark(std::string_view word)
{
    // A comma alone is the one of a list, and no mark of a name that is empty.
    return word.size() > 1 && word.starts_with(',') ? word.substr(1) : word;
}

void expect_no_mark_before(std::string_view given)
{
    const std::string_view word = without_the_mark(given);
    if (word != given && is_a_word_of_the_language(word))
        throw std::invalid_argument{std::format("write {} with no comma: behind a comparison every word is a value", word)};
}

bool is_the_word(std::string_view given, std::string_view word)
{
    const auto small = [](char each) { return std::tolower(each, std::locale::classic()); };
    return std::ranges::equal(given, word, {}, small, small);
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
    translator work{given, of};
    return of == words::of_a_statement ? work.statement() : work.only_a_condition();
}

} // namespace typed
