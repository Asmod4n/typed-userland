// A condition in SQL over the records of the input.
#ifndef TYPED_SQL_HPP
#define TYPED_SQL_HPP

#include <iosfwd>
#include <span>
#include <string>
#include <string_view>

#include <functional>

namespace typed
{

/// Says whether the condition has a `?` that takes an argument.
[[nodiscard]] bool takes_arguments(std::string_view condition);

/// Each `?` in the condition takes one of the arguments, as a text that is never read as SQL. Gives each
/// record of the input for which the condition is true to `take`, as it came, one after the other.
void pass_the_records_that_fit(const std::string &condition, std::span<const std::string_view> arguments,
                               std::istream &input, const std::function<void(std::span<const char>)> &take);

} // namespace typed

#endif
