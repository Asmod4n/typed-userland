// The values that the tools work with. On the wire each of them is a type of `cbor::schema`.
#ifndef TYPED_RECORD_HPP
#define TYPED_RECORD_HPP

#include <cbor/chrono.hpp>
#include <cbor/edn.hpp>
#include <cbor/ip.hpp>
#include <cbor/schema.hpp>

#include <algorithm>
#include <array>
#include <charconv>
#include <chrono>
#include <compare>
#include <concepts>
#include <cstddef>
#include <cstdint>
#include <format>
#include <optional>
#include <ranges>
#include <span>
#include <sstream>
#include <stdexcept>
#include <string>
#include <string_view>
#include <system_error>
#include <utility>
#include <variant>
#include <vector>

namespace typed
{

using bytes = std::span<const std::byte>;
using time_point = std::chrono::sys_time<std::chrono::nanoseconds>;

/// Says "I am a secret". A number for the trial: it is not registered at IANA yet.
inline constexpr std::uint64_t tag_of_a_secret = 1397048146;
/// A secret in a value: hidden, or the bytes that `--secrets` shows.
using secret_view = cbor::tagged_item<std::optional<bytes>, tag_of_a_secret>;

/// What an item is that no other kind of value holds.
/// `time` is a time that says more than nanoseconds of UTC: an offset, the name of a zone, a leap second. `secret` is a
/// secret that holds no bytes, which only somebody else makes.
enum class other_kind : std::uint8_t { network, list, map, undefined, rest, time, secret };

/// A list, a map, `undefined`, a great number and every other item of CBOR, with its own bytes.
struct other_item {
    other_kind kind = other_kind::rest;
    std::vector<char> item;
};

/// A text and a byte string point into the bytes that they were read from.
using value = std::variant<std::nullptr_t, bool, std::uint64_t, std::int64_t, double, std::string_view, bytes,
                           time_point, cbor::ip_address, secret_view, other_item>;

/// A value together with the bytes that it points into, where they are its own. A vector that moves keeps its
/// bytes where they are, and nobody copies one.
struct owned_value {
    owned_value() = default;
    explicit owned_value(value one) : held{std::move(one)} {}
    owned_value(std::vector<char> own, value one) : memory{std::move(own)}, held{std::move(one)} {}
    owned_value(owned_value &&) noexcept = default;
    owned_value &operator=(owned_value &&) noexcept = default;
    owned_value(const owned_value &) = delete;
    owned_value &operator=(const owned_value &) = delete;
    ~owned_value() = default;

    std::vector<char> memory;
    value held = nullptr;
};

/// The same time in nanoseconds, or nothing where they cannot count it.
template <class Duration>
[[nodiscard]] std::optional<time_point> time_of(std::chrono::sys_time<Duration> time)
{
    if (time < std::chrono::ceil<Duration>(time_point::min()) ||
        time > std::chrono::floor<Duration>(time_point::max()))
        return std::nullopt;
    return time_point{time};
}

/// For a value that has to be there by what stands before the call.
template <class T> [[nodiscard]] const T &held_in(const std::optional<T> &one)
{
    if (!one)
        throw std::logic_error{"a value is not there"};
    return *one;
}
template <class T> [[nodiscard]] T held_in(std::optional<T> &&one)
{
    if (!one)
        throw std::logic_error{"a value is not there"};
    return *std::move(one);
}

template <class T> inline constexpr bool is_a_list = false;
template <class T> inline constexpr bool is_a_list<std::vector<T>> = !std::same_as<T, std::byte>;
template <class T> inline constexpr bool is_an_optional = false;
template <class T> inline constexpr bool is_an_optional<std::optional<T>> = true;

/// The one item that a text of the diagnostic notation (EDN) names, or nothing where it is no such text.
[[nodiscard]] std::optional<owned_value> value_from_edn(std::string_view text);

template <class T>
concept whole_number = std::same_as<T, std::uint64_t> || std::same_as<T, std::int64_t>;
/// A value that is equal to another one or not, and has no order.
template <class T>
concept with_no_order =
    std::same_as<T, cbor::ip_address> || std::same_as<T, secret_view> || std::same_as<T, other_item>;

/// Compares two values of one kind. Two kinds have no order, and that is an error.
[[nodiscard]] std::strong_ordering order_of(const value &left, const value &right);

/// Every kind of value is equal to itself or not. Two kinds are never equal.
[[nodiscard]] bool are_equal(const value &left, const value &right);

/// `format` is the base of a whole number, or a std::chars_format.
template <class Number, class... Format>
[[nodiscard]] std::optional<Number> number_from(std::string_view text, Format... format)
{
    Number number{};
    const char *const end = std::to_address(text.end());
    const std::from_chars_result read =
        std::from_chars(std::to_address(text.begin()), end, number, format...);
    if (read.ec != std::errc{} || read.ptr != end)
        return std::nullopt;
    return number;
}

/// Reads the whole text as a type that the library reads from the front of a text.
template <class T> [[nodiscard]] std::optional<T> whole_text_as(std::string_view text)
{
    T read{};
    const cbor::decode_result result = cbor::from_chars(text, read);
    return result && result.offset == text.size() ? std::optional{read} : std::nullopt;
}

/// A day, or a time of RFC 3339. Where it names no offset, it is in UTC, as every time that a tool shows.
[[nodiscard]] inline std::optional<time_point> time_from(std::string_view text)
{
    if (std::optional<cbor::date_time> read = whole_text_as<cbor::date_time>(text)) {
        read->offset = read->offset.value_or(std::chrono::minutes::zero());
        return read->get_sys_time();
    }
    std::istringstream source{std::string{text}};
    std::chrono::sys_days day;
    if (source >> std::chrono::parse("%F", day) && source.peek() == std::istringstream::traits_type::eof())
        return time_of(day);
    return std::nullopt;
}

/// Reads an argument of the command line as the type that the field has. Where the text alone is no such
/// value, it is the diagnostic notation, which names its type: `[1, 2]`, `h'ff'`, `undefined`. The
/// value points into `text` or into `memory`.
[[nodiscard]] value literal_for(const value &field, std::string_view text, owned_value &memory);

} // namespace typed

#endif
