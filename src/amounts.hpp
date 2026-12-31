// Arithmetic on numbers that the system gives, which never wraps around.
#ifndef TYPED_AMOUNTS_HPP
#define TYPED_AMOUNTS_HPP

#include <cstdint>
#include <limits>

namespace typed
{

/// The result where the result does not fit: a file system can give any number.
inline constexpr std::uint64_t greatest = std::numeric_limits<std::uint64_t>::max();

[[nodiscard]] constexpr std::uint64_t sum_of(std::uint64_t left, std::uint64_t right) noexcept
{
    return left > greatest - right ? greatest : left + right;
}

[[nodiscard]] constexpr std::uint64_t difference_of(std::uint64_t left, std::uint64_t right) noexcept
{
    return left < right ? 0 : left - right;
}

[[nodiscard]] constexpr std::uint64_t product_of(std::uint64_t left, std::uint64_t right) noexcept
{
    return right != 0 && left > greatest / right ? greatest : left * right;
}

} // namespace typed

#endif
