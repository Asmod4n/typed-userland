// SQL that a person writes without any quotes, one word for each argument:
// tuql select name, resident from ps where resident gt 100000000 and user = root
#ifndef TYPED_WORDS_HPP
#define TYPED_WORDS_HPP

#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace typed
{

/// The table of the records that come out of the pipe.
inline constexpr std::string_view name_of_the_input = "stdin";

struct sql_of_words {
    /// SQL with a `?` in the place of each value.
    std::string text;
    std::vector<std::string_view> values;
};

/// `SELECT` and `select` are one word. `word` is in small letters.
[[nodiscard]] bool is_the_word(std::string_view given, std::string_view word);

/// Whether a statement of tuql can start with the word. `select *` stands in front of one that starts with
/// `from`, `where`, `order` or `limit`.
[[nodiscard]] bool starts_with_a_select(std::string_view word);
[[nodiscard]] bool starts_behind_the_select(std::string_view word);

enum class words { of_a_statement, of_a_condition };

/// What stands behind a comparison is a value, whatever is in it, and never SQL. Only behind `on` it is a
/// field. Every other argument is one name or one word.
[[nodiscard]] sql_of_words sql_from_words(std::span<const std::string_view> given, words of);

} // namespace typed

#endif
