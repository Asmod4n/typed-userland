// What the program knows of one record. The build compiles this file once for each record, with its name in RECORD.
#include "notation.hpp"
#include "shapes.hpp"

// GCC stops putting small functions into large ones where there are many of them. Clang does better on its own, and
// there the attribute can do the opposite, so it is for GCC only, as in lightning-cbor.
#if defined(__GNUC__) && !defined(__clang__)
#define TYPED_FLATTEN [[gnu::flatten]]
#else
#define TYPED_FLATTEN
#endif

namespace typed
{

namespace
{

/// The type that a member is read as: a view where there is one.
template <class M> struct type_of_the_read : std::type_identity<M> {};
template <> struct type_of_the_read<std::string> : std::type_identity<std::string_view> {};
template <> struct type_of_the_read<owned_bytes> : std::type_identity<bytes> {};
template <class M> struct type_of_the_read<std::optional<M>> : type_of_the_read<M> {};

template <class M>
    requires std::same_as<M, guarded_text>
owned_value value_from(const M &one)
{
    const auto with_its_bytes = [](const owned_bytes &held, auto make) {
        std::vector<char> memory(std::from_range, held | std::views::transform([](std::byte each) {
                                                      return std::to_integer<char>(each);
                                                  }));
        const bytes view = std::as_bytes(std::span{memory});
        return owned_value{std::move(memory), make(view)};
    };
    if (const auto *const plain = std::get_if<owned_bytes>(&one))
        return with_its_bytes(*plain, [](bytes view) { return value{view}; });
    if (const auto *const guarded = std::get_if<secret>(&one)) {
        if (!guarded->content)
            return owned_value{secret_view{}};
        return with_its_bytes(*guarded->content, [](bytes view) { return value{secret_view{view}}; });
    }
    std::string text;
    notation::add(text, one);
    return held_in(value_from_edn(text));
}

/// A list, a map and a part with names have no value of their own, so they become an item of any form.
template <class M>
    requires(!std::same_as<M, guarded_text>)
owned_value value_from(const M &one)
{
    if constexpr (std::unsigned_integral<M> && !std::same_as<M, bool>)
        return owned_value{value{std::uint64_t{one}}};
    else if constexpr (std::signed_integral<M>)
        return owned_value{value{std::int64_t{one}}};
    else if constexpr (std::same_as<M, bool> || std::same_as<M, double> || std::same_as<M, std::string_view> || std::same_as<M, bytes> ||
                       std::same_as<M, time_point>)
        return owned_value{value{one}};
    else if constexpr (std::same_as<M, text_or_bytes>)
        return std::visit([](const auto &held) { return owned_value{value{held}}; }, one);
    else if constexpr (one_of_a_few_words<M>)
        return owned_value{value{text_of_the_word(one)}};
    else if constexpr (std::same_as<M, ip_address>)
        return owned_value{value{address_in(one)}};
    else if constexpr (is_a_fixed_optional<M>)
        return one.first ? value_from(one.second) : owned_value{};
    else {
        std::string text;
        notation::add(text, one);
        return held_in(value_from_edn(text));
    }
}

template <std::size_t N> struct letters {
    char all[N]{};
};
/// `$.name` for the member of a struct.
template <class T, std::size_t Place> inline constexpr auto path_of_the_member = [] {
    constexpr std::string_view name = boost::pfr::get_name<Place, T>();
    constexpr std::string_view root = "$.";
    letters<name.size() + root.size() + 1> made;
    std::ranges::copy(name, std::ranges::copy(root, std::ranges::begin(made.all)).out);
    return made;
}();

template <class T, std::size_t Place> owned_value field_at(std::span<const char> item)
{
    typename type_of_the_read<boost::pfr::tuple_element_t<Place, T>>::type member{};
    const cbor::decode_result read =
        cbor::schema::at_path<cbor::path_expression{path_of_the_member<T, Place>.all}, T>(item, member);
    if (read.ec == cbor::errc::path_not_found)
        return {};
    if (!read)
        throw_for_the_field(read);
    return value_from(member);
}

template <class T> inline constexpr auto names_of = boost::pfr::names_as_array<T>();
template <class T> inline constexpr auto readers_of = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array<owned_value (*)(std::span<const char>), sizeof...(I)>{field_at<T, I>...};
}(std::make_index_sequence<boost::pfr::tuple_size_v<T>>{});

/// What the type of a member says of all its values.
template <class M> constexpr std::optional<sort_of_value> sort_of()
{
    if constexpr (is_a_fixed_optional<M>)
        return sort_of<typename M::second_type>();
    else if constexpr (std::same_as<M, bool>)
        return sort_of_value::logic;
    else if constexpr (std::is_arithmetic_v<M>)
        return sort_of_value::number;
    else if constexpr (one_of_a_few_words<M> || std::same_as<M, std::string_view> || std::same_as<M, text_or_bytes>)
        return sort_of_value::text;
    else if constexpr (std::same_as<M, bytes>)
        return sort_of_value::byte_string;
    else if constexpr (std::same_as<M, time_point>)
        return sort_of_value::time;
    else if constexpr (std::same_as<M, ip_address>)
        return sort_of_value::address;
    else if constexpr (std::same_as<M, guarded_text>)
        return std::nullopt;
    else
        return sort_of_value::list;
}
template <class T> inline constexpr auto sorts_of = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array{sort_of<typename type_of_the_read<boost::pfr::tuple_element_t<I, T>>::type>()...};
}(std::make_index_sequence<boost::pfr::tuple_size_v<T>>{});

template <class M> constexpr std::span<const std::string_view> words_of_the_type()
{
    if constexpr (one_of_a_few_words<M>)
        return words_for<M>;
    else if constexpr (is_a_fixed_optional<M>)
        return words_of_the_type<typename M::second_type>();
    else
        return {};
}
template <class T> inline constexpr auto words_in = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array{words_of_the_type<boost::pfr::tuple_element_t<I, T>>()...};
}(std::make_index_sequence<boost::pfr::tuple_size_v<T>>{});
template <class T> inline constexpr auto absences_in = []<std::size_t... I>(std::index_sequence<I...>) {
    return std::array{(is_an_optional<boost::pfr::tuple_element_t<I, T>> ||
                       is_a_fixed_optional<boost::pfr::tuple_element_t<I, T>>)...};
}(std::make_index_sequence<boost::pfr::tuple_size_v<T>>{});

template <class T> TYPED_FLATTEN cbor::decode_result check_the_record(std::span<const char> item)
{
    T made{};
    const cbor::decode_result read = cbor::schema::decode(item, made);
    if (read)
        notation::check(made);
    return read;
}

template <class T>
inline constexpr format_of_a_record all_of_the_format{.tag = cbor::describe_members<T>::tag,
            .names = names_of<T>,
            .check = check_the_record<T>,
            .readers = readers_of<T>,
            .sorts = sorts_of<T>,
            .words = words_in<T>,
            .can_be_absent = absences_in<T>,
            .write_edn =
                [](std::string &text, std::span<const char> item) {
                    check_the_format<T>();
                    std::format_to(std::back_inserter(text), "{}(", cbor::describe_members<T>::tag);
                    notation::add_the_fields(text, whole_as<T>(item));
                    text += ')';
                }};

} // namespace

template <> const format_of_a_record &format_for<records::RECORD>() noexcept
{
    return all_of_the_format<records::RECORD>;
}

} // namespace typed
