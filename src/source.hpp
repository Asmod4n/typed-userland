// The commands that a statement of tuql can start. What does not stand in the list does not start.
#ifndef TYPED_SOURCE_HPP
#define TYPED_SOURCE_HPP

#include <string>
#include <string_view>
#include <vector>

namespace typed
{

/// The words of the command, such as `ps` or `git log -n 20`, with one blank between them. A command that is
/// not allowed is an error, and nobody asks a shell.
[[nodiscard]] std::vector<std::string> words_of_an_allowed_command(std::string_view command);

} // namespace typed

#endif
