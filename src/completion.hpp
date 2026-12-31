// The Tab key of a shell: what can stand at the end of a line. The formats of the records give the fields.
#ifndef TYPED_COMPLETION_HPP
#define TYPED_COMPLETION_HPP

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace typed
{

struct suggestion {
    std::string word;
    std::string description;
};

/// What can stand at the end of the line. The first line of `asked` names the tools that are links to this program: only
/// the shell knows its aliases. Behind it comes the line of the shell up to the cursor. Nothing on it is run or opened.
/// It is no value where this program cannot say it, and then the shell does what it always did.
[[nodiscard]] std::optional<std::vector<suggestion>> suggestions_for(std::string_view shell, std::string_view asked,
                                                                     bool is_switched_on);

/// The script that brings the Tab key of this shell here, or an empty text for a shell that has none.
[[nodiscard]] std::string script_for(std::string_view shell, std::string_view program);

} // namespace typed

#endif
