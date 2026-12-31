// The only place that makes text of records.
#ifndef TYPED_TABLE_HPP
#define TYPED_TABLE_HPP

#include "formats.hpp"

#include <algorithm>
#include <print>
#include <ranges>

namespace typed
{

using items_of_records = std::vector<std::vector<char>>;
using line = std::vector<std::string>;

/// One line. The notation writes the end of a line inside a text as an escape. The first record has the tag that
/// says that CBOR follows, 55799 (RFC 8949, section 3.4.6).
inline void print_as_edn(std::ostream &destination, std::span<const char> item, bool is_the_first)
{
    if (is_the_first)
        std::println(destination, "55799({})", edn_of_the_record(item));
    else
        std::println(destination, "{}", edn_of_the_record(item));
}

/// A control character or a byte that is not UTF-8 comes out as an escape, so no input can steer the
/// terminal. A cell in quotes is always such an escape: a text that starts with a quote is escaped too, and
/// every other text with a quote or a backslash in it stands as it is.
[[nodiscard]] inline std::string made_safe(std::string_view text)
{
    std::string others{text};
    // Not taken out: that could join two halves of a character that stand apart in the text.
    std::ranges::replace_if(others, [](char each) { return each == '"' || each == '\\'; }, 'x');
    if (!text.starts_with('"') && std::format("{:?}", others) == std::format("\"{}\"", others))
        return std::string{text};
    return std::format("{:?}", text);
}

[[nodiscard]] inline std::string text_of(const value &field)
{
    return std::visit(
        []<class T>(const T &held) -> std::string {
            if constexpr (std::same_as<T, std::nullptr_t>)
                return "-";
            else if constexpr (std::same_as<T, bytes>)
                return made_safe(
                    std::string(std::from_range, held | std::views::transform([](std::byte byte) {
                                                     return std::to_integer<char>(byte);
                                                 })));
            else if constexpr (std::same_as<T, std::string_view>)
                return made_safe(held);
            else if constexpr (with_no_order<T>)
                return edn_of(held);
            else if constexpr (std::same_as<T, time_point>)
                return std::format("{:%FT%TZ}", std::chrono::floor<std::chrono::seconds>(held));
            else
                return std::format("{}", held);
        },
        field);
}

/// An address and a network stand without the notation around it, `IP'192.0.2.1'`, so that `glob` and
/// `substr` see it.
[[nodiscard]] inline std::string text_of_an_item(const value &held)
{
    const std::string text = edn_of(held);
    const auto *const other = std::get_if<other_item>(&held);
    if (!std::holds_alternative<cbor::ip_address>(held) && (other == nullptr || other->kind != other_kind::network))
        return text;
    constexpr char quote = '\'';
    return std::string(std::from_range, text |
                                            std::views::drop_while([](char each) { return each != quote; }) |
                                            std::views::drop(1) |
                                            std::views::take_while([](char each) { return each != quote; }));
}

/// A script works with the value, so a text comes as its bytes. A shell ends a value at a zero byte, so a
/// text with one comes in the diagnostic notation, as every value does that is no plain one.
[[nodiscard]] inline std::string text_for_a_shell(const value &field)
{
    const std::string text = std::visit(
        []<class T>(const T &held) -> std::string {
            if constexpr (std::same_as<T, std::string_view>)
                return std::string{held};
            else if constexpr (std::same_as<T, bytes>)
                return std::string(std::from_range, held | std::views::transform([](std::byte byte) {
                                                        return std::to_integer<char>(byte);
                                                    }));
            else if constexpr (std::same_as<T, time_point>)
                return std::format("{:%FT%TZ}", held);
            else if constexpr (with_no_order<T>)
                return text_of_an_item(held);
            else if constexpr (std::same_as<T, std::nullptr_t>)
                return {};
            else
                return std::format("{}", held);
        },
        field);
    return text.contains('\0') ? edn_of(field) : text;
}

inline void print_the_table(std::ostream &destination, const std::vector<line> &lines)
{
    std::vector<std::size_t> widths(lines.front().size());
    for (const line &each : lines)
        for (const auto &[width, cell] : std::views::zip(widths, each))
            width = std::ranges::max(width, cell.size());
    // Nothing stands behind the last column, so it needs no spaces.
    if (!widths.empty())
        widths.back() = 0;
    for (const line &each : lines) {
        std::string_view between;
        for (const auto &[width, cell] : std::views::zip(widths, each))
            std::print(destination, "{}{:<{}}", std::exchange(between, "  "), cell, width);
        std::println(destination);
    }
}

[[nodiscard]] inline std::string heading_of(const value &key)
{
    const auto *const text = std::get_if<std::string_view>(&key);
    return text != nullptr ? made_safe(*text) : edn_of(key);
}

inline void show_every_field(std::ostream &destination, const items_of_records &items)
{
    const std::vector<fields_of_a_record> rows(std::from_range, items | std::views::transform(fields_of));
    std::vector<value> columns;
    std::vector<std::vector<std::size_t>> places;
    std::vector<line> lines(1);
    // The keys of one record are mostly the ones of the record before.
    std::vector<value> keys_before;
    std::vector<std::size_t> places_before;
    const auto place_of = [&columns](const value &key) {
        const auto known =
            std::ranges::find_if(columns, [&key](const value &column) { return are_equal(column, key); });
        const std::size_t place = std::bit_cast<std::size_t>(std::ranges::distance(columns.begin(), known));
        if (known == columns.end())
            columns.push_back(key);
        return place;
    };
    for (const fields_of_a_record &row : rows) {
        if (!std::ranges::equal(row.keys, keys_before, are_equal)) {
            keys_before = row.keys;
            places_before.assign_range(row.keys | std::views::transform(place_of));
        }
        places.push_back(places_before);
    }
    lines.front().assign_range(columns | std::views::transform(heading_of));
    for (const auto &[row, where] : std::views::zip(rows, places)) {
        std::vector<std::optional<std::string>> cells(columns.size());
        for (const auto &[place, held] : std::views::zip(where, row.held))
            // Of a key that stands twice, the first counts.
            if (!cells.at(place))
                cells.at(place) = text_of(held.held);
        lines.emplace_back(std::from_range, cells | std::views::transform([](const auto &cell) {
                                                return cell.value_or("-");
                                            }));
    }
    print_the_table(destination, lines);
}

inline void show_the_fields(std::ostream &destination, const items_of_records &items,
                            const std::vector<std::string_view> &chosen)
{
    std::vector<line> lines{line(std::from_range, chosen | std::views::transform(made_safe))};
    lines.resize(items.size() + 1);
    for (const std::string_view argument : chosen) {
        const field_name name{argument};
        bool the_field_came = false;
        for (const auto &[item, made] : std::views::zip(items, lines | std::views::drop(1))) {
            const std::optional<owned_value> field = name.find_in(item);
            the_field_came = the_field_came || field.has_value();
            made.push_back(field ? text_of(field->held) : "-");
        }
        if (!the_field_came)
            name.throw_that_no_record_has_it();
    }
    print_the_table(destination, lines);
}

/// The permissions as ls -l writes them.
[[nodiscard]] inline std::string permissions_as_letters(std::string_view type, std::uint64_t permissions)
{
    constexpr std::array types{
        std::pair{std::string_view{"folder"}, 'd'}, std::pair{std::string_view{"link"}, 'l'},
        std::pair{std::string_view{"block"}, 'b'},  std::pair{std::string_view{"character"}, 'c'},
        std::pair{std::string_view{"pipe"}, 'p'},   std::pair{std::string_view{"socket"}, 's'}};
    const auto known = std::ranges::find(types, type, &std::pair<std::string_view, char>::first);
    std::string letters{known == types.end() ? '-' : known->second};
    struct three_bits {
        std::uint64_t read, write, execute, special;
        char special_letter, special_letter_with_no_execute;
    };
    constexpr std::array groups{three_bits{0400, 0200, 0100, 04000, 's', 'S'},
                                three_bits{040, 020, 010, 02000, 's', 'S'},
                                three_bits{04, 02, 01, 01000, 't', 'T'}};
    for (const three_bits &each : groups) {
        const bool runs = (permissions & each.execute) != 0;
        letters += (permissions & each.read) != 0 ? 'r' : '-';
        letters += (permissions & each.write) != 0 ? 'w' : '-';
        if ((permissions & each.special) != 0)
            letters += runs ? each.special_letter : each.special_letter_with_no_execute;
        else
            letters += runs ? 'x' : '-';
    }
    return letters;
}

/// The time in the zone of this computer, as ls writes it. With no data about zones it is UTC, with a Z.
[[nodiscard]] inline std::string local_text_of(const time_point &time)
{
    const auto minute = std::chrono::floor<std::chrono::minutes>(time);
    try {
        return std::format("{:%F %H:%M}", std::chrono::zoned_time{std::chrono::current_zone(), minute});
    } catch (const std::runtime_error &) {
        return std::format("{:%F %H:%MZ}", minute);
    }
}

/// Files look as with ls -l. Every other record is a table of all its fields.
inline void show_as_usual(std::ostream &destination, const items_of_records &items)
{
    static const auto names = std::to_array<field_name>(
        {field_name::of_the_key("path"), field_name::of_the_key("type"), field_name::of_the_key("permissions"),
         field_name::of_the_key("links"), field_name::of_the_key("size"), field_name::of_the_key("user_id"),
         field_name::of_the_key("group_id")});
    static const field_name user = field_name::of_the_key("user");
    static const field_name group = field_name::of_the_key("group");
    static const field_name modified = field_name::of_the_key("modified");
    static const field_name target = field_name::of_the_key("target");
    std::vector<line> lines;
    for (const std::vector<char> &item : items) {
        const std::array<std::optional<owned_value>, names.size()> all = [&item] {
            std::array<std::optional<owned_value>, names.size()> made;
            std::ranges::transform(names, made.begin(), [&item](const field_name &each) { return each.find_in(item); });
            return made;
        }();
        const auto &[path, type, permissions, links, size, user_id, group_id] = all;
        const auto held_as = []<class T>(const std::optional<owned_value> &one, std::type_identity<T>) {
            return one ? std::get_if<T>(&one->held) : nullptr;
        };
        constexpr std::type_identity<std::uint64_t> a_number;
        const auto *const a_path = held_as(path, std::type_identity<bytes>{});
        const auto *const a_type = held_as(type, std::type_identity<std::string_view>{});
        const auto *const its_permissions = held_as(permissions, a_number);
        const auto *const its_links = held_as(links, a_number);
        const auto *const its_size = held_as(size, a_number);
        const auto *const its_user = held_as(user_id, a_number);
        const auto *const its_group = held_as(group_id, a_number);
        if (a_path == nullptr || a_type == nullptr || its_permissions == nullptr || its_links == nullptr ||
            its_size == nullptr || its_user == nullptr || its_group == nullptr)
            return show_every_field(destination, items);
        const auto text_or = [&item](const field_name &name, const std::string &other) {
            const std::optional<owned_value> found = name.find_in(item);
            return found ? text_of(found->held) : other;
        };
        std::string name = text_of(*a_path);
        if (const std::optional<owned_value> found = target.find_in(item))
            name += " -> " + text_of(found->held);
        const std::optional<owned_value> time = modified.find_in(item);
        const auto *const changed = held_as(time, std::type_identity<time_point>{});
        lines.push_back({permissions_as_letters(*a_type, *its_permissions), text_of(*its_links),
                         text_or(user, text_of(*its_user)), text_or(group, text_of(*its_group)), text_of(*its_size),
                         changed != nullptr ? local_text_of(*changed) : "-", name});
    }
    print_the_table(destination, lines);
}

} // namespace typed

#endif
