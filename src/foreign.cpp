#include "foreign.hpp"

#include "formats.hpp"
#include "kinds.hpp"

#include <cbor/path.hpp>
#include <cbor/structs.hpp>

#include <boost/pfr.hpp>

namespace typed::foreign
{

namespace
{

/// Any item at all. It points into the bytes that it was read from.
using any_item = cbor::data_item<char>;

template <class T> std::optional<T> read_as(std::span<const char> item)
{
    T read{};
    const cbor::decode_result result = cbor::structs::decode(item, read);
    return result ? std::optional<T>{std::move(read)} : std::nullopt;
}

any_item item_in(std::span<const char> bytes_of_an_item)
{
    any_item item;
    const cbor::decode_result read = cbor::structs::decode(bytes_of_an_item, item);
    if (!read)
        throw std::logic_error{"these bytes hold no item"};
    return item;
}

/// The fields of a map in the order of the wire. A key can stand twice.
class map_of_any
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

  private:
    std::vector<value_type> fields_;
};

using secret_of_any = cbor::tagged_item<any_item, tag_of_a_secret>;

value value_of(const any_item &item)
{
    using plain_value = std::variant<std::nullptr_t, bool, std::uint64_t, std::int64_t, double, std::string_view,
                                     bytes, time_point>;
    if (const std::optional<plain_value> plain = read_as<plain_value>(item))
        return std::visit([](const auto &held) -> value { return held; }, *plain);
    // Tag 0 and tag 1 are times too. One that nanoseconds cannot count stays an item.
    if (const std::optional<time_point> time = read_as<time_point>(item))
        return *time;
    if (const std::optional<cbor::ip_address> address = read_as<cbor::ip_address>(item))
        return *address;
    if (const std::optional<secret_view> guarded = read_as<secret_view>(item))
        return *guarded;
    if (const auto guarded = read_as<secret_of_any>(item))
        return other_item{other_kind::secret, std::vector<char>(std::from_range, std::span<const char>{item})};
    const auto kind = [&item] {
        if (read_as<cbor::ip_network>(item))
            return other_kind::network;
        if (read_as<std::vector<any_item>>(item))
            return other_kind::list;
        if (read_as<cbor::undefined_t>(item))
            return other_kind::undefined;
        return read_as<map_of_any>(item) ? other_kind::map : other_kind::rest;
    };
    return other_item{kind(), std::vector<char>(std::from_range, std::span<const char>{item})};
}

/// A time in the form of the tools is a time and nothing more. Every other one keeps its own bytes, because it can say
/// more.
value as_it_came(const any_item &item)
{
    value held = value_of(item);
    if (const auto *const time = std::get_if<time_point>(&held)) {
        std::vector<char> as_the_tools_write_it;
        cbor::structs::encode(as_the_tools_write_it, *time);
        if (item != item_in(as_the_tools_write_it))
            return other_item{other_kind::time, std::vector<char>(std::from_range, std::span<const char>{item})};
    }
    return held;
}

template <class T> bool put_into(T &member, const any_item &item);

/// Each field finds its member by its name. A field that no member has must not get lost, so such a record keeps its
/// own fields, and so does one with a field too few or of another type.
template <class T> bool put_the_fields_into(T &made, std::span<const char> item)
{
    const std::optional<map_of_any> fields = read_as<map_of_any>(item);
    if (!fields)
        return false;
    static constexpr auto names = boost::pfr::names_as_array<T>();
    std::size_t found = 0;
    bool fits = true;
    boost::pfr::for_each_field(made, [&]<class M>(M &member, std::size_t place) {
        const auto field = std::ranges::find_if(*fields, [&](const map_of_any::value_type &each) {
            return read_as<std::string_view>(each.first) == names.at(place);
        });
        if (field == fields->end()) {
            fits = fits && (is_an_optional<M> || is_a_fixed_optional<M>);
            return;
        }
        ++found;
        fits = fits && put_into(member, field->second);
    });
    return fits && found == fields->size();
}

template <class T> bool put_into(T &member, const any_item &item)
{
    const auto put = [&member](auto read) {
        if (read)
            member = std::move(*read);
        return read.has_value();
    };
    if constexpr (one_of_a_few_words<T>) {
        const std::optional<std::string_view> text = read_as<std::string_view>(item);
        return text && put(word_from<T>(*text));
    } else if constexpr (std::same_as<T, ip_address>) {
        const std::optional<cbor::ip_address> one = read_as<cbor::ip_address>(item);
        return one && put(std::optional{fixed(*one)});
    } else if constexpr (is_a_fixed_optional<T>) {
        member.first = true;
        return put_into(member.second, item);
    } else if constexpr (is_an_optional<T>) {
        return put_into(member.emplace(), item);
    } else if constexpr (is_a_list<T>) {
        const std::optional<std::vector<any_item>> all = read_as<std::vector<any_item>>(item);
        return all && std::ranges::all_of(*all, [&member](const any_item &each) {
            return put_into(member.emplace_back(), each);
        });
    } else if constexpr (requires { cbor::describe_members<T>::tag; }) {
        return put_the_fields_into(member, item);
    } else if constexpr (std::same_as<T, time_point>) {
        const value held = as_it_came(item);
        const auto *const time = std::get_if<time_point>(&held);
        return time != nullptr && put(std::optional{*time});
    } else {
        return put(read_as<T>(item));
    }
}

/// The tag of the kind says which struct it is.
template <class T> bool took_the_struct(std::uint64_t tag, std::span<const char> fields, std::vector<char> &into)
{
    T made{};
    if (tag != cbor::describe_members<T>::tag || !put_the_fields_into(made, fields))
        return false;
    cbor::schema::encode(into, made);
    return true;
}
bool took_a_struct(std::uint64_t tag, std::span<const char> item, std::vector<char> &into)
{
    return [&]<std::size_t... I>(std::index_sequence<I...>) {
        return (took_the_struct<std::tuple_element_t<I, every_record>>(tag, item, into) || ...);
    }(std::make_index_sequence<std::tuple_size_v<every_record>>{});
}

/// The text of the shape for these keys. The keys of a log are the same in line after line.
const std::string &shape_for(const map_of_any &fields)
{
    static std::string keys_before;
    static std::string shape_before = "[]";
    std::string keys;
    for (const any_item &key : fields | std::views::keys)
        keys.append_range(std::span<const char>{key});
    if (keys != keys_before) {
        const std::vector<value> all(std::from_range, fields | std::views::keys | std::views::transform(value_of));
        shape_before = text_of_the_shape(all);
        keys_before = std::move(keys);
    }
    return shape_before;
}

} // namespace

void take(std::span<const char> item, std::vector<char> &into)
{
    const std::optional<std::size_t> place = place_of_the_kind(item);
    const std::uint32_t kind = place ? every_kind.at(*place).tag : 0;
    const std::span<const char> without_the_kind = place ? item.subspan(size_of_a_head) : item;
    if (place && took_a_struct(kind, without_the_kind, into))
        return;
    if (const std::optional<map_of_any> fields = read_as<map_of_any>(without_the_kind)) {
        const std::vector<value> held(std::from_range,
                                      *fields | std::views::values | std::views::transform(as_it_came));
        return append_a_record_as_it_came(into, kind, shape_for(*fields), held);
    }
    if (format_of(item) != nullptr)
        throw std::runtime_error{std::format("an item with the tag {} is no record of this format", kind)};
    append_a_record_as_it_came(into, 0, "[]", std::array{as_it_came(item_in(item))});
}

owned_value value_in(std::vector<char> item)
{
    value held = value_of(item_in(item));
    return {std::move(item), std::move(held)};
}

std::optional<other_kind> kind_of(bytes item)
{
    const std::vector<char> characters(std::from_range, item | std::views::transform([](std::byte each) {
                                                            return std::to_integer<char>(each);
                                                        }));
    any_item whole;
    const cbor::decode_result read = cbor::structs::decode(characters, whole);
    if (!read || read.offset != characters.size())
        return std::nullopt;
    const value held = as_it_came(whole);
    const auto *const other = std::get_if<other_item>(&held);
    return other == nullptr ? std::nullopt : std::optional{other->kind};
}

owned_value content_of(const other_item &secret)
{
    const any_item inside = held_in(read_as<secret_of_any>(secret.item)).content;
    return value_in(std::vector<char>(std::from_range, std::span<const char>{inside}));
}

std::vector<std::vector<char>> elements_of(const other_item &list)
{
    std::vector<std::vector<char>> made;
    const std::vector<any_item> all = held_in(read_as<std::vector<any_item>>(list.item));
    for (const any_item &each : all)
        take(each, made.emplace_back());
    return made;
}
std::vector<owned_value> values_of(const other_item &list)
{
    std::vector<owned_value> made;
    const std::vector<any_item> all = held_in(read_as<std::vector<any_item>>(list.item));
    for (const any_item &each : all)
        made.push_back(value_in(std::vector<char>(std::from_range, std::span<const char>{each})));
    return made;
}

bool have_one_meaning(std::span<const char> left, std::span<const char> right)
{
    return item_in(left) == item_in(right);
}

std::optional<std::size_t> fault_of_the_path(std::string_view path)
{
    constexpr std::array empty_map{'\xa0'};
    any_item ignored;
    const cbor::decode_result read = cbor::structs::at_path(std::span<const char>{empty_map}, ignored, path);
    return read.ec == cbor::errc::not_valid_path ? std::optional{read.offset} : std::nullopt;
}

namespace
{

std::optional<any_item> item_at(std::span<const char> item, std::string_view path)
{
    any_item found;
    const cbor::decode_result read = cbor::structs::at_path(item, found, path);
    if (read.ec == cbor::errc::path_not_found || read.ec == cbor::errc::incorrect_type)
        return std::nullopt;
    if (!read)
        throw std::runtime_error{std::format("{:?} cannot be read, see byte {} of the item: {}", path, read.offset,
                                             make_error_code(read.ec).message())};
    return found;
}

} // namespace

owned_value find(std::span<const char> item, std::string_view path)
{
    const std::optional<any_item> found = item_at(item, path);
    return found ? value_in(std::vector<char>(std::from_range, std::span<const char>{*found})) : owned_value{};
}

std::optional<std::vector<std::vector<char>>> list_at(std::span<const char> item, std::string_view path)
{
    const std::optional<any_item> found = item_at(item, path);
    if (!found)
        return std::nullopt;
    const value held = value_of(*found);
    if (std::holds_alternative<std::nullptr_t>(held))
        return std::vector<std::vector<char>>{};
    const auto *const list = std::get_if<other_item>(&held);
    if (list == nullptr || list->kind != other_kind::list)
        throw std::invalid_argument{std::format("{} names a value that is no list", path)};
    return elements_of(*list);
}

} // namespace typed::foreign
