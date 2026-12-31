// where condition, in SQL, or where field eq|ne|lt|le|gt|ge|has|like value: passes the records that fit, byte
// for byte. A plain text on the input, as in where "text like '%ERROR%'" <app.log, is one record for each
// line.
#include "like.hpp"
#include "sql.hpp"
#include "tool.hpp"
#include "tools.hpp"
#include "words.hpp"

#include <array>

namespace
{

using namespace typed;

struct comparison {
    std::string_view word;
    bool (*fits)(const value &, const value &);
};

constexpr std::array comparisons{
    comparison{"eq", are_equal},
    comparison{"ne", [](const value &field, const value &literal) { return !are_equal(field, literal); }},
    comparison{"lt", [](const value &field, const value &literal) { return order_of(field, literal) < 0; }},
    comparison{"le", [](const value &field, const value &literal) { return order_of(field, literal) <= 0; }},
    comparison{"gt", [](const value &field, const value &literal) { return order_of(field, literal) > 0; }},
    comparison{"ge", [](const value &field, const value &literal) { return order_of(field, literal) >= 0; }},
};

/// Says whether a text or a byte string holds the other one.
bool holds(const value &field, const value &part)
{
    return std::visit(
        []<class L, class R>(const L &whole, const R &inside) -> bool {
            if constexpr (std::same_as<L, R> && (std::same_as<L, std::string_view> || std::same_as<L, bytes>))
                return std::ranges::contains_subrange(whole, inside);
            else
                throw std::invalid_argument{"has takes a field that is a text or a byte string"};
        },
        field, part);
}

void filter(const arguments &given, record_writer &output)
{
    const auto pass = [&output](const sql_with_values &made) {
        pass_the_records_that_fit(made.text, made.values, std::cin,
                                  [&output](std::span<const char> item) { output.write(item); });
    };
    if (const std::optional<sql_with_values> made = sql_in_one_text(given))
        return pass(*made);
    if (!given.empty() && given.front().contains('?'))
        throw std::invalid_argument{"a value for SQL in one text has a name: where .param set :min 5 \"size > :min\""};
    if (given.empty())
        throw std::invalid_argument{"use: where size gt 5 and name like %.log, or as one text of SQL: where "
                                    "\"size > 5 and name like '%.log'\""};
    constexpr auto other_words = std::to_array<std::string_view>({"has", "like"});
    if (given.size() != 3 || (!std::ranges::contains(comparisons, given.at(1), &comparison::word) &&
                              !std::ranges::contains(other_words, given.at(1))))
        return pass(sql_from_words(given, words::of_a_condition));
    const field_name name{given.at(0)};
    const auto chosen = std::ranges::find(comparisons, given.at(1), &comparison::word);
    const bool asks_for_a_part = given.at(1) == "has";
    std::optional<like_pattern> pattern;
    if (given.at(1) == "like")
        pattern.emplace(given.at(2));
    if (!asks_for_a_part && !pattern && chosen == comparisons.end())
        throw std::invalid_argument{
            std::format("{:?} is no comparison; use eq, ne, lt, le, gt, ge, has or like", given.at(1))};

    owned_value memory;
    // The value means something else for each kind of a field, and it is read once for each.
    std::optional<std::size_t> kind_of_the_literal;
    value literal;
    bool a_record_came = false;
    bool the_field_came = false;
    item_reader input{std::cin, plain_text::is_lines};
    // Any other field of a line needs its record first.
    if (asks_for_a_part && given.at(0) == "text")
        input.want_lines_with(given.at(2));
    while (const std::optional<std::span<const char>> item = input.next()) {
        a_record_came = true;
        const std::optional<owned_value> found = name.find_in(*item);
        if (!found)
            continue;
        const value &field = found->held;
        the_field_came = true;
        const auto fits = [&] {
            if (pattern)
                return pattern->fits(field);
            if (kind_of_the_literal != field.index()) {
                literal = literal_for(field, given.at(2), memory);
                kind_of_the_literal = field.index();
            }
            return asks_for_a_part ? holds(field, literal) : chosen->fits(field, literal);
        };
        if (fits())
            output.write(*item);
    }
    if (a_record_came && !the_field_came)
        name.throw_that_no_record_has_it();
}

} // namespace

int typed::tools::where(const call &from)
{
    return run(role::of_its_own, from, filter);
}
