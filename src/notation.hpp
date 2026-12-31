// The diagnostic notation (EDN) of the types of the records. The library writes each value, and the names of the fields
// come from the struct, because the wire does not have them.
#ifndef TYPED_NOTATION_HPP
#define TYPED_NOTATION_HPP

#include "foreign.hpp"
#include "formats.hpp"
#include "kinds.hpp"

#include <boost/pfr.hpp>
#include <simdutf.h>

namespace typed::notation
{

template <class T> inline constexpr bool is_a_map = false;
template <class K, class T> inline constexpr bool is_a_map<std::map<K, T>> = true;
template <class T> inline constexpr bool is_a_choice = false;
template <class... Ts> inline constexpr bool is_a_choice<std::variant<Ts...>> = true;
template <class T>
concept part_with_names = requires { cbor::describe_members<T>::tag; };

/// The bytes of one value. The encoder of the library takes a struct, so the value stands alone in one, and the place
/// of the member is where it starts. Nothing stands behind it.
template <class T> void add_a_leaf(std::string &text, const T &one)
{
    constexpr std::uint64_t tag_of_no_record = 104601;
    using alone = behind_a_tag<T, tag_of_no_record>;
    std::vector<char> made;
    cbor::schema::encode(made, alone{one});
    const std::span<const char> whole{made};
    T ignored{};
    const cbor::decode_result read = cbor::schema::at_path<"$.held", alone>(whole, ignored);
    if (!read)
        throw std::logic_error{"a value cannot be read back"};
    add_the_item(text, whole.subspan(read.offset));
}

using address_on_the_wire = std::variant<address_of_version_4, address_of_version_6>;
[[nodiscard]] inline address_on_the_wire wire_of(const cbor::ip_address &one)
{
    if (one.is_v4()) {
        address_of_version_4 made{};
        std::ranges::copy(one.octets(), made.content.begin());
        return made;
    }
    address_of_version_6 made{};
    std::ranges::copy(one.octets(), made.content.begin());
    return made;
}

template <class T> void add(std::string &text, const T &one);

template <class T> void add_the_fields(std::string &text, const T &one)
{
    static constexpr auto names = boost::pfr::names_as_array<T>();
    text += '{';
    std::string_view between;
    boost::pfr::for_each_field(one, [&]<class M>(const M &member, std::size_t place) {
        const auto add_it = [&](const auto &held) {
            std::format_to(std::back_inserter(text), "{}\"{}\": ", std::exchange(between, ", "), names.at(place));
            add(text, held);
        };
        if constexpr (is_a_fixed_optional<M>) {
            if (member.first)
                add_it(member.second);
        } else if constexpr (is_an_optional<M>) {
            if (member)
                add_it(*member);
        } else {
            add_it(member);
        }
    });
    text += '}';
}

template <class T> void add(std::string &text, const T &one)
{
    if constexpr (std::same_as<T, bool> || whole_number<T>) {
        std::format_to(std::back_inserter(text), "{}", one);
    } else if constexpr (one_of_a_few_words<T>) {
        std::format_to(std::back_inserter(text), "\"{}\"", text_of_the_word(one));
    } else if constexpr (std::same_as<T, ip_address>) {
        add(text, address_in(one));
    } else if constexpr (std::same_as<T, cbor::ip_address>) {
        std::visit([&text](const auto &on_the_wire) { add(text, on_the_wire); }, wire_of(one));
    } else if constexpr (is_a_choice<T>) {
        std::visit([&text](const auto &held) { add(text, held); }, one);
    } else if constexpr (is_a_list<T>) {
        text += '[';
        std::string_view between;
        for (const auto &each : one) {
            text += std::exchange(between, ", ");
            add(text, each);
        }
        text += ']';
    } else if constexpr (is_a_map<T>) {
        text += '{';
        std::string_view between;
        for (const auto &[key, held] : one) {
            text += std::exchange(between, ", ");
            add(text, key);
            text += ": ";
            add(text, held);
        }
        text += '}';
    } else if constexpr (part_with_names<T>) {
        add_the_fields(text, one);
    } else {
        add_a_leaf(text, one);
    }
}

/// Throws for what the library lets pass, because schema does not know of it: a text that is not UTF-8, a number that
/// stands for no word, an address with no version, and an item that is not what it says.
template <class T> void check(const T &one)
{
    if constexpr (std::same_as<T, std::string_view> || std::same_as<T, std::string>) {
        if (!simdutf::validate_utf8(one))
            throw std::runtime_error{"the input holds a text that is not UTF-8"};
    } else if constexpr (one_of_a_few_words<T>) {
        std::ignore = text_of_the_word(one);
    } else if constexpr (std::same_as<T, ip_address>) {
        std::ignore = address_in(one);
    } else if constexpr (std::same_as<T, item_on_the_wire>) {
        if (foreign::kind_of(one.item) != one.kind)
            throw std::runtime_error{"the input holds an item that is not what its record says"};
    } else if constexpr (is_a_fixed_optional<T>) {
        if (one.first)
            check(one.second);
    } else if constexpr (is_an_optional<T>) {
        if (one)
            check(*one);
    } else if constexpr (is_a_choice<T>) {
        std::visit([](const auto &held) { check(held); }, one);
    } else if constexpr (is_a_list<T>) {
        std::ranges::for_each(one, [](const auto &each) { check(each); });
    } else if constexpr (is_a_map<T>) {
        for (const auto &[key, held] : one) {
            check(key);
            check(held);
        }
    } else if constexpr (part_with_names<T>) {
        boost::pfr::for_each_field(one, [](const auto &member) { check(member); });
    }
}

} // namespace typed::notation

#endif
