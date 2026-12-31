// The commands that a statement of tuql can start. What does not stand in the list does not start.
#ifndef TYPED_SOURCE_HPP
#define TYPED_SOURCE_HPP

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace typed
{

/// The text between two quotes, where a quote in it stands twice, as SQL has it.
[[nodiscard]] std::string in_quotes(std::string_view text, char quote);

/// Takes such a text from the start of `rest`, with its quotes. Gives nothing where the last quote is
/// missing.
[[nodiscard]] std::optional<std::string> take_the_quoted(std::string_view &rest);

/// Takes each blank at the start away.
void skip_blanks(std::string_view &rest);

/// The text of a command that has these words. A word with a blank or a double quote in it stands in double
/// quotes: `ls "my files"`.
[[nodiscard]] std::string text_of_a_command(const std::vector<std::string> &words);

/// The words of the command, such as `ps`, `git log -n 20` or `ls "my files"`. A command that is
/// not allowed is an error, and nobody asks a shell.
[[nodiscard]] std::vector<std::string> words_of_an_allowed_command(std::string_view command);

} // namespace typed

#endif
