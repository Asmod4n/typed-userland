// The items that the tools pass, and their fields: a key and a value of every kind that CBOR has.
#ifndef TYPED_RECORD_HPP
#define TYPED_RECORD_HPP

#include "kinds.hpp"

#include <cbor/chrono.hpp>
#include <cbor/doc_end.hpp>
#include <cbor/edn.hpp>
#include <cbor/ip.hpp>
#include <cbor/owning.hpp>
#include <cbor/path.hpp>
#include <cbor/structs.hpp>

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
/// Any item at all. It points into the bytes that it was read from.
using any_item = cbor::data_item<char>;

/// Reads an item as a `T`, or gives nothing where it is no `T`. A view in it points into the message.
template <class T> [[nodiscard]] std::optional<T> read_as(std::span<const char> item)
{
    T read{};
    const cbor::decode_result result = cbor::structs::decode(item, read);
    return result ? std::optional<T>{std::move(read)} : std::nullopt;
}

/// The first item in these bytes. They hold one; if not, that is an error of this program.
[[nodiscard]] inline any_item item_in(std::span<const char> bytes_of_an_item)
{
    any_item item;
    const cbor::decode_result read = cbor::structs::decode(bytes_of_an_item, item);
    if (!read)
        throw std::logic_error{"these bytes hold no item"};
    return item;
}

/// An item together with its bytes, so that the one never lives longer than the other.
using owned_item = cbor::owning<any_item, std::vector<char>>;

inline void fill(owned_item &destination, std::vector<char> bytes_of_an_item)
{
    destination.replace(std::move(bytes_of_an_item));
    const cbor::decode_result read = cbor::structs::decode(destination);
    if (!read)
        throw std::logic_error{"these bytes hold no item"};
}

/// The kinds that have an order. A text and a byte string point into the bytes that they were read from.
using plain_value = std::variant<std::nullptr_t, bool, std::uint64_t, std::int64_t, double, std::string_view,
                                 bytes, time_point>;
/// A plain value, or an item of every other kind: an array, a map, a tag, undefined, a bignum.
using value = std::variant<std::nullptr_t, bool, std::uint64_t, std::int64_t, double, std::string_view, bytes,
                           time_point, any_item>;

/// The same time in nanoseconds, or nothing where they cannot count it.
template <class Duration>
[[nodiscard]] std::optional<time_point> time_of(std::chrono::sys_time<Duration> time)
{
    if (time < std::chrono::ceil<Duration>(time_point::min()) ||
        time > std::chrono::floor<Duration>(time_point::max()))
        return std::nullopt;
    return time_point{time};
}

[[nodiscard]] inline value value_of(const any_item &item)
{
    if (const std::optional<plain_value> plain = read_as<plain_value>(item))
        return std::visit([](const auto &held) -> value { return held; }, *plain);
    // Tag 0 and tag 1 are times too. One that nanoseconds cannot count stays an item.
    if (const std::optional<time_point> time = read_as<time_point>(item))
        return *time;
    return item;
}

/// The fields of a map in the order of the wire. Of a key that stands twice, the first counts, as in at_path,
/// so that every tool sees the same record.
class record
{
  public:
    using key_type = any_item;
    using mapped_type = any_item;
    using value_type = std::pair<any_item, any_item>;
    using iterator = std::vector<value_type>::iterator;
    using const_iterator = std::vector<value_type>::const_iterator;

    std::pair<iterator, bool> try_emplace(any_item key, any_item held = {})
    {
        return {fields_.insert(fields_.end(), {key, held}), true};
    }
    void clear() noexcept { fields_.clear(); }
    [[nodiscard]] std::size_t size() const noexcept { return fields_.size(); }
    [[nodiscard]] iterator begin() noexcept { return fields_.begin(); }
    [[nodiscard]] iterator end() noexcept { return fields_.end(); }
    [[nodiscard]] const_iterator begin() const noexcept { return fields_.begin(); }
    [[nodiscard]] const_iterator end() const noexcept { return fields_.end(); }
    [[nodiscard]] std::optional<any_item> find(const any_item &key) const
    {
        const auto found = std::ranges::find(fields_, key, &value_type::first);
        return found == fields_.end() ? std::nullopt : std::optional{found->second};
    }

  private:
    std::vector<value_type> fields_;
};

/// The one place that takes a record apart: its fields, or nothing where the item is no record.
[[nodiscard]] inline std::optional<record> fields_in(std::span<const char> item)
{
    return read_as<record>(without_the_format(item));
}

/// The one item that a text of the diagnostic notation (EDN) names, or nothing where it is no such text.
[[nodiscard]] inline std::optional<std::vector<char>> item_from_edn(std::string_view text)
{
    std::vector<char> message;
    const cbor::decode_result read = cbor::parse_edn(message, text);
    if (!read)
        return std::nullopt;
    const cbor::decode_result end = cbor::doc_end(message);
    if (!end || end.offset != message.size())
        return std::nullopt;
    return message;
}

/// The field that an argument of the command line names. It is a path: `size` is `$.size`, `user.name` is
/// `$.user.name`, and a text that starts with `$` is a JSONPath query as it stands. An argument that is no
/// path is a key in the diagnostic notation: `7`, `h'ff'`, `[1, 2]`, `"a b"`.
class field_name
{
  public:
    explicit field_name(std::string_view argument)
        : argument_{argument},
          path_{argument.starts_with('$') ? std::string{argument} : std::format("$.{}", argument)}
    {
        constexpr std::array empty_map{'\xa0'};
        any_item ignored;
        const cbor::decode_result read =
            cbor::structs::at_path(std::span<const char>{empty_map}, ignored, std::string_view{path_});
        if (read.ec == cbor::errc::not_valid_path) {
            std::optional<std::vector<char>> key;
            if (!argument.starts_with('$'))
                key = item_from_edn(argument);
            if (!key)
                throw std::invalid_argument{
                    std::format("{:?} is no path and no key: see character {}", path_, read.offset)};
            fill(key_, std::move(*key));
            path_.clear();
        } else {
            std::vector<char> key;
            cbor::structs::encode(key, argument);
            fill(key_, std::move(key));
        }
    }

    [[nodiscard]] std::string_view argument() const noexcept { return argument_; }
    /// The key under which a new record holds this field.
    [[nodiscard]] any_item key() const noexcept { return *key_; }

    /// The one place that reads a field. An item that cannot have this field, and a null, are no field.
    [[nodiscard]] std::optional<any_item> find_in(std::span<const char> item) const
    {
        any_item found;
        if (path_.empty()) {
            const std::optional<record> fields = fields_in(item);
            found = fields.value_or(record{}).find(key()).value_or(any_item{});
        } else {
            const cbor::decode_result read = cbor::structs::at_path(item, found, std::string_view{path_});
            if (read.ec == cbor::errc::path_not_found || read.ec == cbor::errc::incorrect_type)
                return std::nullopt;
            if (!read)
                throw std::runtime_error{std::format("{:?} cannot be read, see byte {} of the item: {}",
                                                     path_, read.offset, make_error_code(read.ec).message())};
        }
        if (found.empty() || read_as<std::nullptr_t>(found))
            return std::nullopt;
        return found;
    }

    [[nodiscard]] std::optional<value> value_in(std::span<const char> item) const
    {
        return find_in(item).transform(value_of);
    }

    [[noreturn]] void throw_that_no_record_has_it() const
    {
        throw std::invalid_argument{std::format("no record has the field {:?}", argument_)};
    }

  private:
    std::string_view argument_;
    std::string path_;
    owned_item key_;
};

template <class T>
concept whole_number = std::same_as<T, std::uint64_t> || std::same_as<T, std::int64_t>;

/// Compares two values of one kind. Two kinds have no order, and that is an error.
[[nodiscard]] inline std::strong_ordering order_of(const value &left, const value &right)
{
    return std::visit(
        []<class L, class R>(const L &x, const R &y) -> std::strong_ordering {
            if constexpr (whole_number<L> && whole_number<R>) {
                if (std::cmp_equal(x, y))
                    return std::strong_ordering::equal;
                return std::cmp_less(x, y) ? std::strong_ordering::less : std::strong_ordering::greater;
            } else if constexpr (std::same_as<L, any_item> || std::same_as<R, any_item>) {
                throw std::invalid_argument{
                    "only a number, a text, a byte string, a time and a bool have an order"};
            } else if constexpr (std::same_as<L, std::nullptr_t> || !std::same_as<L, R>) {
                throw std::invalid_argument{"two values of different types have no order"};
            } else if constexpr (std::same_as<L, bytes>) {
                return std::lexicographical_compare_three_way(x.begin(), x.end(), y.begin(), y.end());
            } else {
                return std::strong_order(x, y);
            }
        },
        left, right);
}

/// Every kind of value is equal to itself or not. Two kinds are never equal.
[[nodiscard]] inline bool are_equal(const value &left, const value &right)
{
    return std::visit(
        []<class L, class R>(const L &x, const R &y) -> bool {
            if constexpr (whole_number<L> && whole_number<R>)
                return std::cmp_equal(x, y);
            else if constexpr (!std::same_as<L, R>)
                return false;
            else if constexpr (std::same_as<L, bytes>)
                return std::ranges::equal(x, y);
            else if constexpr (std::same_as<L, double>)
                return std::strong_order(x, y) == 0;
            else
                return x == y;
        },
        left, right);
}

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
[[nodiscard]] inline value literal_for(const value &field, std::string_view text, owned_item &memory)
{
    const std::optional<value> read = std::visit(
        [text, &memory]<class T>(const T &held) -> std::optional<value> {
            if constexpr (whole_number<T>) {
                if (const auto positive = number_from<std::uint64_t>(text))
                    return *positive;
                return number_from<std::int64_t>(text);
            } else if constexpr (std::same_as<T, double>) {
                return number_from<double>(text);
            } else if constexpr (std::same_as<T, bool>) {
                if (text == "true" || text == "false")
                    return text == "true";
                return std::nullopt;
            } else if constexpr (std::same_as<T, std::string_view>) {
                return text;
            } else if constexpr (std::same_as<T, bytes>) {
                return std::as_bytes(std::span{text});
            } else if constexpr (std::same_as<T, time_point>) {
                return time_from(text);
            } else if constexpr (std::same_as<T, any_item>) {
                const std::optional<cbor::ip_address> named = whole_text_as<cbor::ip_address>(text);
                if (!named || !read_as<cbor::ip_address>(held))
                    return std::nullopt;
                std::vector<char> item;
                cbor::structs::encode(item, *named);
                fill(memory, std::move(item));
                return *memory;
            } else {
                return std::nullopt;
            }
        },
        field);
    if (read)
        return *read;
    if (std::optional<std::vector<char>> item = item_from_edn(text)) {
        fill(memory, std::move(*item));
        const value named = value_of(*memory);
        if (named.index() == field.index() || std::holds_alternative<any_item>(field))
            return named;
    }
    throw std::invalid_argument{std::format("{:?} is no value of the type of the field", text)};
}

} // namespace typed

#endif
