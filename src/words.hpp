// SQL that a person writes without any quotes, one word for each argument:
// tuql select name, resident from ps where resident gt 100000000 and user = root
#ifndef TYPED_WORDS_HPP
#define TYPED_WORDS_HPP

#include "sql.hpp"

#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace typed
{

/// The table of the records that come out of the pipe.
inline constexpr std::string_view name_of_the_input = "stdin";

struct sql_with_values {
    /// SQL with the name of a parameter in the place of each value.
    std::string text;
    std::vector<parameter> values;
};

/// `.param set :name VALUE`, as often as it is there, and then the SQL as one text, as the shell of SQLite takes it.
/// There, VALUE is an expression of SQL, and here it is a text. One argument alone is SQL as well. Gives nothing where
/// the arguments are words.
[[nodiscard]] std::optional<sql_with_values> sql_in_one_text(std::span<const std::string_view> given);

/// `SELECT` and `select` are one word. `word` is in small letters.
[[nodiscard]] bool is_the_word(std::string_view given, std::string_view word);

/// Whether a statement of tuql can start with the word. `select *` stands in front of one that starts with
/// `from`, `where`, `order` or `limit`.
[[nodiscard]] bool starts_with_a_select(std::string_view word);
[[nodiscard]] bool starts_behind_the_select(std::string_view word);

enum class words { of_a_statement, of_a_condition };

/// What stands behind a comparison is a value, whatever is in it, and never SQL. Only behind `on` it is a
/// field. Every other argument is one name or one word.
[[nodiscard]] sql_with_values sql_from_words(std::span<const std::string_view> given, words of);

} // namespace typed

#endif
