// A condition in SQL over the records of the input.
#ifndef TYPED_SQL_HPP
#define TYPED_SQL_HPP

#include <iosfwd>
#include <span>
#include <string>

#include <functional>

namespace typed
{

/// Gives each record of the input for which the condition is true to `take`, as it came, one after the other.
void pass_the_records_that_fit(const std::string &condition, std::istream &input,
                               const std::function<void(std::span<const char>)> &take);

} // namespace typed

#endif
