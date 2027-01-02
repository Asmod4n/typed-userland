// SQL that a person writes without any quotes, one word for each argument:
// tuql SELECT name resident FROM ps WHERE resident GT 100000000 AND user EQ root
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

/// `a.b` is a list in the records of the input, and `stdin.b` is one directly in them. No tool has a name with a dot, and a
/// command with a name of a file has a blank too.
[[nodiscard]] bool names_a_list(std::string_view table);

struct sql_with_values {
    /// SQL with the name of a parameter in the place of each value.
    std::string text;
    std::vector<parameter> values;
};

/// The pattern of `LIKE` for the value of `HAS`, `STARTS` and `ENDS`, where each character of the value stands for itself.
[[nodiscard]] std::optional<std::string> pattern_for(std::string_view comparison, std::string_view part);

/// Each of them is in capitals, and none can be the name of a field.
[[nodiscard]] bool is_a_word_of_the_language(std::string_view word);

/// `,ORDER` is the field `ORDER`, and `,"$folder"` is a folder, also where it has the name of a word of the language. No shell
/// changes this character, and in SQL no name and no value starts with it.
[[nodiscard]] std::string_view without_the_mark(std::string_view word);

/// Behind a comparison every word is a value as it is, so there is no mark, and a value from a variable never loses a
/// character. Somebody who writes `EQ ,LIMIT` means `LIMIT`, and learns that from an error.
void expect_no_mark_before(std::string_view given);

/// In one text of SQL, `SELECT` and `select` are one word. `word` is in small letters.
[[nodiscard]] bool is_the_word(std::string_view given, std::string_view word);

/// Whether a statement of tuql can start with the word. `select *` stands in front of one that starts with
/// `from`, `where`, `order` or `limit`.
[[nodiscard]] bool starts_with_a_select(std::string_view word);
[[nodiscard]] bool starts_behind_the_select(std::string_view word);

enum class words { of_a_statement, of_a_condition };

/// The words of the language are in capitals. What stands behind a comparison is a value, whatever is in it, and behind `ON`
/// it is a field. Every other word is a field.
[[nodiscard]] sql_with_values sql_from_words(std::span<const std::string_view> given, words of);

} // namespace typed

#endif
