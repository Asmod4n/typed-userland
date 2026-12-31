// A condition in SQL over the records of the input.
#ifndef TYPED_SQL_HPP
#define TYPED_SQL_HPP

#include "record.hpp"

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

/// Gives each row of the answer of one select: the shape of its fields and their values, which are there until the next
/// row. Each table is a tool that this program starts. Each `?` takes one of the arguments, as in the condition.
void give_the_answer(const std::string &statement, std::span<const std::string_view> arguments,
                     const std::function<void(std::string_view, std::span<const value>)> &take);

} // namespace typed

#endif
