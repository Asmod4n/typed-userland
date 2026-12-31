// The check that a record has the fields that its format promises. It runs while the program is compiled, so
// a record that changed with no new version does not compile.
#ifndef TYPED_SHAPES_HPP
#define TYPED_SHAPES_HPP

#include "kinds.hpp"
#include "records.hpp"

#include <boost/pfr.hpp>

namespace typed
{

/// The type of a field as a word, for the table above.
template <class T> struct word_for_a_type;

template <class T> consteval std::string word_of()
{
    return word_for_a_type<T>::make();
}

template <class Record> consteval std::string fields_of_the_type()
{
    std::string made;
    constexpr auto names = boost::pfr::names_as_array<Record>();
    [&]<std::size_t... I>(std::index_sequence<I...>) {
        // append_range and not a std::string of the name: with the sanitizers, GCC cannot say at compile time
        // that the address of the name is not null.
        ((made += I == 0 ? "" : " ", made.append_range(names.at(I)), made += ":",
          made += word_of<boost::pfr::tuple_element_t<I, Record>>()),
         ...);
    }(std::make_index_sequence<names.size()>{});
    return made;
}

template <one_of_a_few_words T> consteval std::string words_with_a_bar()
{
    std::string made;
    for (const std::string_view word : words_for<T>)
        ((made += made.empty() ? "" : "|")).append_range(word);
    return made;
}

template <class T> struct word_for_a_type {
    static consteval std::string make()
    {
        if constexpr (std::same_as<T, bool>)
            return "bool";
        else if constexpr (std::unsigned_integral<T>)
            return "uint";
        else if constexpr (std::signed_integral<T>)
            return "int";
        else if constexpr (std::floating_point<T>)
            return "float";
        else if constexpr (std::same_as<T, std::string> || std::same_as<T, std::string_view>)
            return "text";
        else if constexpr (std::same_as<T, bytes> || std::same_as<T, std::vector<std::byte>>)
            return "bytes";
        else if constexpr (one_of_a_few_words<T>)
            return "<" + words_with_a_bar<T>() + ">";
        else
            return "{" + fields_of_the_type<T>() + "}";
    }
};
template <class Duration> struct word_for_a_type<std::chrono::sys_time<Duration>> {
    static consteval std::string make() { return "time"; }
};
template <std::size_t N> struct word_for_a_type<std::array<std::byte, N>> {
    static consteval std::string make() { return "bytes"; }
};
template <class Key, class Held> struct word_for_a_type<std::map<Key, Held>> {
    static consteval std::string make() { return "{" + word_of<Key>() + ":" + word_of<Held>() + "}"; }
};
template <class T> struct word_for_a_type<std::optional<T>> {
    static consteval std::string make() { return word_of<T>() + "?"; }
};
template <class T>
    requires(!std::same_as<T, std::byte>)
struct word_for_a_type<std::vector<T>> {
    static consteval std::string make() { return "[" + word_of<T>() + "]"; }
};
template <class T> struct word_for_a_type<fixed_optional<T>> {
    static consteval std::string make() { return word_of<T>() + "?"; }
};
template <> struct word_for_a_type<ip_address> {
    static consteval std::string make() { return "52(bytes)|54(bytes)"; }
};
template <class First, class... Rest> struct word_for_a_type<std::variant<First, Rest...>> {
    static consteval std::string make() { return (word_of<First>() + ... + ("|" + word_of<Rest>())); }
};
template <class T, auto Tag> struct word_for_a_type<cbor::basic_tagged_item<T, Tag>> {
    static consteval std::string make()
    {
        constexpr std::uint64_t base = 10;
        std::string digits;
        for (std::uint64_t rest = Tag.number; rest != 0; rest /= base)
            digits.insert(digits.begin(), std::string_view{"0123456789"}.at(rest % base));
        return digits + "(" + word_of<T>() + ")";
    }
};

/// A text as an argument of a template, so that the compiler shows it in a message.
template <std::size_t N> struct fixed_text {
    std::array<char, N> characters{};
    consteval fixed_text() = default;
    consteval fixed_text(const char (&text)[N]) { std::ranges::copy(text, characters.begin()); }
    consteval explicit fixed_text(std::string_view text) { std::ranges::copy(text, characters.begin()); }
    bool operator==(const fixed_text &) const = default;
    [[nodiscard]] consteval std::string_view text() const { return {characters.data(), N - 1}; }
};

template <fixed_text OfTheRecord, fixed_text InTheTable> consteval bool are_the_same()
{
    if constexpr (std::same_as<decltype(OfTheRecord), decltype(InTheTable)>)
        return OfTheRecord == InTheTable;
    else
        return false;
}

/// Refuses a record with no tag, with a tag that has no line in the list, and with other fields than the
/// line.
template <class Record> consteval void check_the_format()
{
    static_assert(
        requires { cbor::describe_members<Record>::tag; }, "src/records.hpp gives this record no tag");
    constexpr std::uint64_t tag = cbor::describe_members<Record>::tag;
    constexpr std::size_t place = static_cast<std::size_t>(
        std::ranges::distance(every_kind.begin(), std::ranges::find(every_kind, tag, &kind::tag)));
    static_assert(place != every_kind.size(), "src/kinds.inc has no line for this tag");
    constexpr std::size_t size = fields_of_the_type<Record>().size() + 1;
    static_assert(
        are_the_same<fixed_text<size>{std::string_view{fields_of_the_type<Record>()}},
                     fixed_text<every_kind.at(place).fields.size() + 1>{every_kind.at(place).fields}>(),
        "the fields changed: this is a new version, with the next number and a line in src/kinds.inc");
}

/// The line for the records of an original, which chooses the fields itself.
consteval std::size_t place_of_an_original(std::string_view name)
{
    std::size_t place = 0;
    while (every_kind.at(place).name != name)
        ++place;
    if (every_kind.at(place).fields != "*")
        throw std::invalid_argument{"this format has fields of its own"};
    return place;
}

static_assert(
    [] {
        std::vector<std::uint64_t> numbers(std::from_range, every_kind | std::views::transform(&kind::tag));
        std::ranges::sort(numbers);
        return std::ranges::adjacent_find(numbers) == numbers.end();
    }(),
    "two formats have one number");

} // namespace typed

#endif
