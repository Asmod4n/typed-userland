// Every format of a record has a tag of CBOR of its own: one number for one format and one version of it. So
// a reader knows from the first bytes what it has. The name of the tool does not matter: ls and find give one
// format, and a program of somebody else can give it too. A number never changes its meaning. Where the
// fields of a record or their types change, that is a new version with the next number, and the old line
// stays for the readers.
#ifndef TYPED_KINDS_HPP
#define TYPED_KINDS_HPP

#include <cbor/structs.hpp>

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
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
    std::uint64_t tag;
    /// Each field with its type. `*` says that the original chooses the fields, as in the JSON of ip.
    std::string_view fields;
};

inline constexpr std::array every_kind{
#include "kinds.inc"
};

/// The bytes of a tag of this list, as they stand before the record.
inline constexpr std::size_t size_of_a_head = 5;
using head_of_a_format = std::array<char, size_of_a_head>;

/// The head for each line of the list, from the encoder of the library.
inline constexpr auto every_head = []<std::size_t... I>(std::index_sequence<I...>) {
    constexpr auto head = []<std::size_t Place>() {
        std::array<char, size_of_a_head + 1> item{};
        const cbor::encode_result written =
            cbor::structs::encode(item, cbor::tagged_item<std::nullptr_t, every_kind.at(Place).tag>{});
        if (!written)
            throw std::logic_error{"a tag of the list does not take 5 bytes"};
        head_of_a_format made{};
        // The null at the end holds the place of the record.
        std::ranges::copy(item | std::views::take(made.size()), made.begin());
        return made;
    };
    return std::array{head.template operator()<I>()...};
}(std::make_index_sequence<every_kind.size()>{});

/// The record behind its tag, and an item with no tag of this list as it is.
[[nodiscard]] constexpr std::span<const char> without_the_format(std::span<const char> item) noexcept
{
    const bool has_one = std::ranges::any_of(
        every_head, [item](const head_of_a_format &head) { return std::ranges::starts_with(item, head); });
    return has_one ? item.subspan(size_of_a_head) : item;
}

} // namespace typed

#endif
