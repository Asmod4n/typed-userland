// Every format of a record has a tag of CBOR of its own: one number for one format and one version of it. So
// a reader knows from the first bytes what it has. The name of the tool does not matter: ls and find give one
// format, and a program of somebody else can give it too. A number never changes its meaning. Where the
// fields of a record or their types change, that is a new version with the next number, and the old line
// stays for the readers.
#ifndef TYPED_KINDS_HPP
#define TYPED_KINDS_HPP

#include <cbor/schema.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>

namespace typed
{

struct kind {
    std::string_view name;
    std::uint32_t version;
    /// 100000 + 100 * format + version. These are numbers for the trial: they are not registered at IANA yet,
    /// and nobody else had one of 100000 to 109999 on 2026-12-31.
    std::uint32_t tag;
    /// Each field with its type. `*` says that the original chooses the fields, as in the JSON of ip.
    std::string_view fields;
};

inline constexpr std::array every_kind{
#include "kinds.inc"
};

/// Its tag stands before it on the wire, as before every struct of the library.
template <class T, std::uint64_t Tag> struct behind_a_tag {
    T held;
};

} // namespace typed

template <class T, std::uint64_t Tag> struct cbor::describe_members<typed::behind_a_tag<T, Tag>> {
    static constexpr std::uint64_t tag = Tag;
};

namespace typed
{

/// The bytes of a tag of this list, as they stand before the record.
inline constexpr std::size_t size_of_a_head = 5;
using head_of_a_format = std::array<char, size_of_a_head>;

template <std::uint64_t Tag> inline constexpr head_of_a_format head_with_the_tag = [] {
    constexpr std::size_t size_of_an_array_with_a_bool = 2;
    std::array<char, size_of_a_head + size_of_an_array_with_a_bool> item{};
    const cbor::encode_result written = cbor::schema::encode(item, behind_a_tag<bool, Tag>{});
    if (!written)
        throw std::logic_error{"a tag of the list does not take 5 bytes"};
    head_of_a_format made{};
    std::ranges::copy(item | std::views::take(made.size()), made.begin());
    return made;
}();

/// The head for each line of the list.
inline constexpr auto every_head = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array{head_with_the_tag<every_kind.at(I).tag>...};
}(std::make_index_sequence<every_kind.size()>{});
static_assert(std::ranges::is_sorted(every_kind, {}, &kind::tag), "the lines stand in the order of their tags");

/// The line of the list with this tag.
[[nodiscard]] constexpr std::size_t place_of_the_tag(std::uint64_t tag)
{
    const auto found = std::ranges::find(every_kind, tag, &kind::tag);
    if (found == every_kind.end())
        throw std::logic_error{"the list has no line with this tag"};
    return std::bit_cast<std::size_t>(std::ranges::distance(every_kind.begin(), found));
}

[[nodiscard]] constexpr bool stands_before(const head_of_a_format &left, std::span<const char, size_of_a_head> right) noexcept
{
    return std::ranges::lexicographical_compare(left, right, [](char one, char other) {
        return std::bit_cast<std::uint8_t>(one) < std::bit_cast<std::uint8_t>(other);
    });
}

/// Says whether the number is one of these tools, also of a version that this program does not know.
[[nodiscard]] constexpr bool has_a_number_of_these_tools(std::span<const char> item) noexcept
{
    constexpr std::uint64_t one_before = 99999;
    constexpr std::uint64_t last = 109999;
    if (item.size() < size_of_a_head)
        return false;
    const auto head = item.first<size_of_a_head>();
    return stands_before(head_with_the_tag<one_before>, head) &&
           !stands_before(head_with_the_tag<last>, head);
}

/// The line of the list whose tag stands before the item, or nothing.
[[nodiscard]] constexpr std::optional<std::size_t> place_of_the_kind(std::span<const char> item) noexcept
{
    if (item.size() < size_of_a_head)
        return std::nullopt;
    const auto starts_with = [item](const head_of_a_format &head) { return std::ranges::starts_with(item, head); };
    // All the tags have the same first bytes, and the bytes of a number have the order of the numbers.
    const auto found = std::ranges::partition_point(every_head, [item](const head_of_a_format &head) {
        return stands_before(head, item.first<size_of_a_head>());
    });
    if (found == every_head.end() || !starts_with(*found))
        return std::nullopt;
    return std::bit_cast<std::size_t>(std::ranges::distance(every_head.begin(), found));
}

} // namespace typed

#endif
