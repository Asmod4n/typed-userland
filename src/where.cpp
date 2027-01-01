// where size GT 5 AND user EQ root, or one text with a condition of SQL: passes the records that fit, byte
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
    comparison{"EQ", are_equal},
    comparison{"NE", [](const value &field, const value &literal) { return !are_equal(field, literal); }},
    comparison{"LT", [](const value &field, const value &literal) { return order_of(field, literal) < 0; }},
    comparison{"LE", [](const value &field, const value &literal) { return order_of(field, literal) <= 0; }},
    comparison{"GT", [](const value &field, const value &literal) { return order_of(field, literal) > 0; }},
    comparison{"GE", [](const value &field, const value &literal) { return order_of(field, literal) >= 0; }},
};

/// Says whether a text or a byte string holds the other one.
bool holds(const value &field, const value &part)
{
    return std::visit(
        []<class L, class R>(const L &whole, const R &inside) -> bool {
            if constexpr (std::same_as<L, R> && (std::same_as<L, std::string_view> || std::same_as<L, bytes>))
                return std::ranges::contains_subrange(whole, inside);
            else
                throw std::invalid_argument{"HAS takes a field that is a text or a byte string"};
        },
        field, part);
}

void filter(const arguments &given, record_writer &output)
{
    const auto pass = [&output](const sql_with_values &made) {
        pass_the_records_that_fit(made.text, made.values, std::cin,
                                  [&output](std::span<const char> item) { output.write(item); });
    };
    if (given.empty())
        throw std::invalid_argument{"use: where size GT 5 AND name ENDS .log, or as one text of SQL: where "
                                    "\"size > 5 and name like '%.log'\""};
    if (given.size() == 1)
        return pass({.text = std::string{given.front()}, .values = {}});
    constexpr auto other_words = std::to_array<std::string_view>({"HAS", "STARTS", "ENDS", "LIKE"});
    if (given.size() != 3 || is_a_word_of_the_language(given.front()) || (!std::ranges::contains(comparisons, given.at(1), &comparison::word) &&
                              !std::ranges::contains(other_words, given.at(1))))
        return pass(sql_from_words(given, words::of_a_condition));
    expect_no_mark_before(given.at(2));
    const field_name name{without_the_mark(given.at(0))};
    const auto chosen = std::ranges::find(comparisons, given.at(1), &comparison::word);
    const bool asks_for_a_part = given.at(1) == "HAS";
    if (asks_for_a_part && given.at(2).empty())
        throw std::invalid_argument{"the value of HAS is empty"};
    std::optional<like_pattern> pattern;
    std::string text_of_the_pattern;
    if (!asks_for_a_part && chosen == comparisons.end()) {
        text_of_the_pattern = pattern_for(given.at(1), given.at(2)).value_or(std::string{given.at(2)});
        pattern.emplace(text_of_the_pattern);
    }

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
