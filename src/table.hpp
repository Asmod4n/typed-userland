// The only place that makes text of records.
#ifndef TYPED_TABLE_HPP
#define TYPED_TABLE_HPP

#include "record.hpp"

#include <cbor/edn.hpp>

#include <algorithm>
#include <print>
#include <ranges>

namespace typed
{

using items_of_records = std::vector<std::vector<char>>;
using line = std::vector<std::string>;

/// One line. The notation writes the end of a line inside a text as an escape.
[[nodiscard]] inline std::string edn_of(std::span<const char> item)
{
    std::string text;
    const cbor::decode_result made = cbor::diagnose(text, item);
    if (!made)
        throw std::runtime_error{std::format("an item has no text: {}", make_error_code(made.ec).message())};
    return text;
}

inline void print_as_edn(std::ostream &destination, std::span<const char> item)
{
    std::println(destination, "{}", edn_of(item));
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
            else if constexpr (std::same_as<T, any_item>)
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
[[nodiscard]] inline std::string text_of_an_item(const any_item &item)
{
    const std::string text = edn_of(item);
    if (!read_as<cbor::ip_network>(item))
        return text;
    constexpr char quote = '\'';
    return std::string(std::from_range, text |
                                            std::views::drop_while([](char each) { return each != quote; }) |
                                            std::views::drop(1) |
                                            std::views::take_while([](char each) { return each != quote; }));
}

/// A script works with the value, so a text comes as its bytes. A shell ends a value at a zero byte, so a
/// text with one comes in the diagnostic notation, as every value does that is no plain one.
[[nodiscard]] inline std::string text_for_a_shell(const any_item &item)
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
            else if constexpr (std::same_as<T, any_item>)
                return text_of_an_item(held);
            else if constexpr (std::same_as<T, std::nullptr_t>)
                return {};
            else
                return std::format("{}", held);
        },
        value_of(item));
    return text.contains('\0') ? edn_of(item) : text;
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

/// The fields of a map. Every other item is one field whose key is `$`, the root in a path.
[[nodiscard]] inline record fields_of(std::span<const char> whole)
{
    static constexpr std::string_view root = "\x61$";
    if (std::optional<record> fields = fields_in(whole))
        return std::move(*fields);
    record alone;
    alone.try_emplace(item_in(root), item_in(without_the_format(whole)));
    return alone;
}

[[nodiscard]] inline std::string heading_of(const any_item &key)
{
    const std::optional<std::string_view> text = read_as<std::string_view>(key);
    return text ? made_safe(*text) : edn_of(key);
}

inline void show_every_field(std::ostream &destination, const items_of_records &items)
{
    const std::vector<record> rows(std::from_range, items | std::views::transform(fields_of));
    std::vector<any_item> columns;
    for (const record &row : rows)
        for (const any_item &key : row | std::views::keys)
            if (!std::ranges::contains(columns, key))
                columns.push_back(key);
    std::vector<line> lines{line(std::from_range, columns | std::views::transform(heading_of))};
    for (const record &row : rows)
        lines.emplace_back(std::from_range,
                           columns | std::views::transform([&row](const any_item &key) {
                               return row.find(key).transform(value_of).transform(text_of).value_or("-");
                           }));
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
            const std::optional<value> field = name.value_in(item);
            the_field_came = the_field_came || field.has_value();
            made.push_back(field ? text_of(*field) : "-");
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
    struct file {
        bytes path;
        std::string_view type;
        std::uint64_t permissions;
        std::uint64_t links;
        std::uint64_t size;
        std::uint64_t user_id;
        std::uint64_t group_id;
        std::optional<std::string_view> user;
        std::optional<std::string_view> group;
        std::optional<time_point> modified;
        std::optional<bytes> target;
    };
    std::vector<line> lines;
    for (const std::vector<char> &item : items) {
        file read{};
        const cbor::decode_result result = cbor::structs::decode(std::span<const char>{item}, read);
        if (!result)
            return show_every_field(destination, items);
        std::string name = text_of(read.path);
        if (read.target)
            name += " -> " + text_of(*read.target);
        lines.push_back({permissions_as_letters(read.type, read.permissions), std::format("{}", read.links),
                         read.user ? made_safe(*read.user) : std::format("{}", read.user_id),
                         read.group ? made_safe(*read.group) : std::format("{}", read.group_id),
                         std::format("{}", read.size), read.modified ? local_text_of(*read.modified) : "-",
                         name});
    }
    print_the_table(destination, lines);
}

} // namespace typed

#endif
