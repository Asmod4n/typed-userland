// The count of records that head and tail take from the arguments.
#ifndef TYPED_COUNT_HPP
#define TYPED_COUNT_HPP

#include "tool.hpp"

namespace typed
{

[[nodiscard]] inline std::uint64_t count_from(const arguments &given)
{
    constexpr std::uint64_t usual_count = 10;
    if (given.empty())
        return usual_count;
    const std::optional<std::uint64_t> count =
        given.size() == 2 && given.front() == "-n" ? number_from<std::uint64_t>(given.back()) : std::nullopt;
    if (!count)
        throw std::invalid_argument{"use: -n count"};
    return *count;
}

} // namespace typed

#endif
