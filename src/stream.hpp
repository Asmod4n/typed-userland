// The records of a stream, one at a time: a CBOR sequence (RFC 8742), or a text that a person wrote, in the
// diagnostic notation of CBOR (EDN) or in JSON.
#ifndef TYPED_STREAM_HPP
#define TYPED_STREAM_HPP

#include "foreign.hpp"
#include "formats.hpp"
#include "lines.hpp"

#include <cbor/doc_end.hpp>
#include <cbor/edn.hpp>

#include <algorithm>
#include <array>
#include <bit>
#include <cstddef>
#include <cstdint>
#include <format>
#include <iostream>
#include <istream>
#include <memory_resource>
#include <new>
#include <optional>
#include <ranges>
#include <span>
#include <stdexcept>
#include <string_view>
#include <utility>
#include <vector>

namespace typed
{

inline constexpr std::size_t greatest_size_of_an_item = 1024UZ * 1024UZ;
/// A record of the tools takes more bytes than the map that it was made of: up to 12 bytes for a field that had 2.
inline constexpr std::size_t greatest_size_of_a_record = 8UZ * greatest_size_of_an_item;
inline constexpr std::size_t greatest_size_of_a_text = 256UZ * 1024UZ * 1024UZ;
inline constexpr std::size_t size_of_a_read = 64UZ * 1024UZ;
inline constexpr std::string_view blank = " \t\r\n";

/// Without the tag, the first item of CBOR has to be a map: its first byte is 0xa0 to 0xbf (RFC 8949, section
/// 3.1), and no text in UTF-8 starts with such a byte. Behind it, and behind the tag, every item passes.
[[nodiscard]] constexpr bool starts_a_record(char first) noexcept
{
    constexpr std::uint8_t first_map = 0xa0;
    constexpr std::uint8_t last_map = 0xbf;
    const auto byte = std::bit_cast<std::uint8_t>(first);
    return byte >= first_map && byte <= last_map;
}

/// The head of tag 55799, which says that CBOR follows (RFC 8949, section 3.4.6). No text in UTF-8 holds it.
inline constexpr std::string_view head_of_self_described_cbor = "\xd9\xd9\xf7";

/// The tools write this where they have no record, because the tag needs an item: 55799(undefined).
inline constexpr std::string_view no_records = "\xd9\xd9\xf7\xf7";
inline constexpr std::string_view no_records_in_edn = "55799(undefined)";

/// Says that an input holds records of CBOR, from its first characters. Only the tag says it for certain: a
/// text in an old character set can start with the byte of a map.
[[nodiscard]] constexpr bool says_that_it_is_cbor(std::string_view start) noexcept
{
    return start.starts_with(head_of_self_described_cbor);
}

/// The same tag in the diagnostic notation. Without it, EDN looks like JSON and like any other text.
inline constexpr std::string_view head_of_self_described_edn = "55799(";
inline constexpr std::size_t size_of_the_longest_tag = head_of_self_described_edn.size();

[[nodiscard]] constexpr bool says_that_it_is_typed(std::string_view start) noexcept
{
    return says_that_it_is_cbor(start) || start.starts_with(head_of_self_described_edn);
}

/// The first piece that arrives can end inside the tag.
[[nodiscard]] constexpr bool can_become_a_tag(std::string_view start) noexcept
{
    const auto is_a_part_of = [start](std::string_view tag) { return start.size() < tag.size() && tag.starts_with(start); };
    return is_a_part_of(head_of_self_described_cbor) || is_a_part_of(head_of_self_described_edn);
}

enum class format : std::uint8_t { cbor, edn };

/// What the tag at the start of the standard input says. The first command of a pipeline chooses the format, and
/// every other one goes on with it. Nothing, where there is no input, or no tag on it.
[[nodiscard]] inline std::optional<format> &format_of_the_pipeline() noexcept
{
    static std::optional<format> one;
    return one;
}

/// What a text is that has no tag of CBOR.
enum class plain_text : std::uint8_t { is_a_fault, is_lines };

/// Says whether a text is records in EDN or JSON, from its first characters that are not blank: `{`, a number
/// of a tag with its bracket, or one of the two in an array. Every other text is lines: a log can start with
/// `2026-12-17` and with `[2026-12-17]`. Gives nothing where the characters do not say it yet.
[[nodiscard]] constexpr std::optional<bool> starts_with_records(std::string_view text) noexcept
{
    if (text.starts_with('[')) {
        text.remove_prefix(std::ranges::min(text.find_first_not_of(blank, 1), text.size()));
        if (text.starts_with(']'))
            return true;
    }
    constexpr std::size_t digits_of_the_greatest_tag = 20;
    const std::size_t digits = std::ranges::min(text.find_first_not_of("0123456789"), text.size());
    if (digits > digits_of_the_greatest_tag)
        return false;
    if (digits == text.size())
        return std::nullopt;
    return digits > 0 ? text.at(digits) == '(' : text.starts_with('{');
}

/// The first three bits of an array are 100 (RFC 8949, section 3.1).
[[nodiscard]] constexpr bool has_an_array_behind_its_tag(std::span<const char> item) noexcept
{
    constexpr std::uint8_t first_array = 0x80;
    constexpr std::uint8_t last_array = 0x9f;
    if (item.size() <= size_of_a_head)
        return false;
    const auto byte = std::bit_cast<std::uint8_t>(item.subspan(size_of_a_head).front());
    return byte >= first_array && byte <= last_array;
}

/// The tag changes no meaning, so every tool sees the record without it.
[[nodiscard]] constexpr std::span<const char> without_the_tag(std::span<const char> item) noexcept
{
    while (std::string_view{item}.starts_with(head_of_self_described_cbor))
        item = item.subspan(head_of_self_described_cbor.size());
    return item;
}

/// Memory from the heap with a limit for one block, so that an item of a text that never ends is an error.
class memory_for_an_item final : public std::pmr::memory_resource
{
    void *do_allocate(std::size_t size, std::size_t alignment) override
    {
        if (size > 2 * greatest_size_of_an_item)
            throw std::bad_alloc{};
        return heap_->allocate(size, alignment);
    }
    void do_deallocate(void *place, std::size_t size, std::size_t alignment) override
    {
        heap_->deallocate(place, size, alignment);
    }
    [[nodiscard]] bool do_is_equal(const std::pmr::memory_resource &other) const noexcept override
    {
        return this == &other;
    }

    std::pmr::memory_resource *heap_ = std::pmr::new_delete_resource();
};

class item_reader
{
  public:
    explicit item_reader(std::istream &source, plain_text other = plain_text::is_a_fault)
        : source_{source}, other_text_{other}
    {
    }

    /// The caller asks for lines with this part only. It is a hint: a record without the part can come too.
    void want_lines_with(std::string_view part) { wanted_ = part; }

    /// Gives the bytes of the next item, or nothing at the end of the input. The bytes are valid until the
    /// next call. An item that has arrived complete is given at once and does not wait for the next one. Only
    /// an array around the whole text is read up to its end first.
    [[nodiscard]] std::optional<std::span<const char>> next()
    {
        if (!format_is_known_)
            learn_the_format();
        for (;;) {
            const std::span<const char> rest = std::span<const char>{buffer_}.subspan(used_);
            if (!rest.empty()) {
                const std::span<const char> record = without_the_tag(rest);
                const std::size_t start = rest.size() - record.size();
                cbor::decode_result item = is_of_the_tools(record) ? check(record) : cbor::doc_end(rest);
                if (is_of_the_tools(record))
                    item.offset += start;
                if (item) {
                    const std::span<const char> whole = rest.first(item.offset);
                    used_ += item.offset;
                    if (std::string_view{whole} == no_records || starts_a_shape(record))
                        continue;
                    if (is_of_the_tools(record))
                        return whole.subspan(start);
                    // Nobody but the version that wrote it knows the names of its fields, so no condition fits it.
                    if (has_a_number_of_these_tools(record) && has_an_array_behind_its_tag(record))
                        throw std::runtime_error{std::format("the input holds a record of a version that this program "
                                                             "does not know, see byte {}", dropped_ + used_ - item.offset + start)};
                    foreign_.clear();
                    foreign::take(without_the_tag(whole), foreign_);
                    return foreign_;
                }
                if (item.ec != cbor::errc::unexpected_end)
                    throw_for(item, is_of_the_tools(record) ? "holds a record that is not of its format"
                                                            : "is not well-formed CBOR");
                const bool is_a_record = is_of_the_tools(record);
                if (rest.size() >= (is_a_record ? greatest_size_of_a_record : greatest_size_of_an_item))
                    throw_for(item, is_a_record ? "holds a record larger than 8 MiB" : "holds an item larger than 1 MiB");
            }
            if (!more_comes()) {
                if (rest.empty())
                    return std::nullopt;
                throw_for({rest.size(), cbor::errc::unexpected_end}, "ends inside an item");
            }
        }
    }

  private:
    /// Behind the tag of a format, a record of these tools is an array, and one of somebody else has names.
    [[nodiscard]] static bool is_of_the_tools(std::span<const char> item) noexcept
    {
        return starts_a_free_record(item) || starts_a_shape(item) || (format_of(item) != nullptr && has_an_array_behind_its_tag(item));
    }
    [[nodiscard]] static cbor::decode_result check(std::span<const char> item)
    {
        if (starts_a_free_record(item))
            return check_a_free_record(item);
        if (starts_a_shape(item))
            return learn_the_shape(item);
        return format_of(item)->check(item);
    }

    [[noreturn]] void throw_for(const cbor::decode_result &at, const char *what) const
    {
        throw std::runtime_error{std::format("the input {}, see byte {}: {}", what,
                                             dropped_ + used_ + at.offset, make_error_code(at.ec).message())};
    }
    [[noreturn]] static void throw_for_the_text(cbor::errc code, std::size_t place)
    {
        throw std::runtime_error{std::format("the input is no EDN and no JSON, see byte {}: {}", place,
                                             make_error_code(code).message())};
    }

    /// Reads on as long as the input can still start with this tag.
    void wait_for_the_whole(std::string_view tag, std::size_t place)
    {
        const auto start = [&] { return std::string_view{buffer_}.substr(place); };
        while (start().size() < tag.size() && tag.starts_with(start()) && more_bytes_come())
            continue;
    }
    void note(format said) const
    {
        if (&source_ == &std::cin)
            format_of_the_pipeline() = said;
    }

    void learn_the_format()
    {
        std::size_t place = std::string_view::npos;
        const auto can_be_lines = [&] { return other_text_ == plain_text::is_lines; };
        while (place == std::string_view::npos &&
               !(can_be_lines() && buffer_.size() > greatest_size_of_an_item) && more_bytes_come())
            place = std::string_view{buffer_}.find_first_not_of(blank);
        format_is_known_ = true;
        if (place == std::string_view::npos) {
            if (can_be_lines())
                return read_lines();
            buffer_.clear();
            return;
        }
        wait_for_the_whole(head_of_self_described_cbor, 0);
        if (says_that_it_is_cbor(std::string_view{buffer_}))
            return note(format::cbor);
        if (starts_a_record(buffer_.front()))
            return;
        wait_for_the_whole(head_of_self_described_edn, place);
        if (std::string_view{buffer_}.substr(place).starts_with(head_of_self_described_edn))
            note(format::edn);
        if (can_be_lines()) {
            const auto are_records = [&] {
                return starts_with_records(std::string_view{buffer_}.substr(place));
            };
            while (!are_records() && buffer_.size() <= greatest_size_of_an_item && more_bytes_come())
                continue;
            if (!are_records().value_or(false))
                return read_lines();
        }
        const std::string_view characters = std::string_view{buffer_}.substr(place);
        if (characters.starts_with('[')) {
            read_the_array_from(place);
            return;
        }
        const std::vector<char> first_block = std::exchange(buffer_, {});
        read_the_block(text_.emplace(&memory_), std::string_view{first_block});
    }

    void read_lines()
    {
        const std::vector<char> first_block = std::exchange(buffer_, {});
        lines_.emplace(wanted_).write(buffer_, std::string_view{first_block});
    }
    [[nodiscard]] bool more_lines_come(lines_of_a_text &lines)
    {
        drop_what_was_used();
        if (const std::optional<std::string_view> block = next_block()) {
            lines.write(buffer_, *block);
            return true;
        }
        if (std::exchange(text_has_ended_, true))
            return false;
        lines.finish(buffer_);
        return true;
    }

    [[nodiscard]] bool more_comes()
    {
        if (lines_)
            return more_lines_come(*lines_);
        return text_ ? more_items_of_the_text_come(*text_) : more_bytes_come();
    }

    /// The array around the whole text is taken off, so that each of its elements is a record.
    void read_the_array_from(std::size_t first)
    {
        while (more_bytes_come())
            if (buffer_.size() > greatest_size_of_a_text)
                throw std::runtime_error{"the input is an array of text larger than 256 MiB"};
        const std::string_view all{buffer_};
        const std::string_view text = all.substr(first, all.find_last_not_of(blank) - first + 1);
        const bool has_its_end = text.size() > 1 && text.ends_with(']');
        std::vector<char> message;
        const cbor::decode_result read =
            cbor::parse_edn(message, has_its_end ? text.substr(1, text.size() - 2) : text);
        if (!read)
            throw_for_the_text(read.ec, first + (has_its_end ? 1U : 0U) + read.offset);
        buffer_ = std::move(message);
    }

    /// Puts the items that a block makes whole into the buffer. A fault waits until they are read.
    void read_the_block(cbor::edn_stream_parser &text, std::string_view block)
    {
        try {
            const cbor::decode_result read = text.write(buffer_, block);
            fault_of_the_text_ = read;
        } catch (const std::bad_alloc &) {
            throw std::runtime_error{"the input holds an item of text larger than 1 MiB"};
        }
    }

    /// Waits for more of the text. It gives false at the end.
    [[nodiscard]] bool more_items_of_the_text_come(cbor::edn_stream_parser &text)
    {
        if (!fault_of_the_text_)
            throw_for_the_text(fault_of_the_text_.ec, fault_of_the_text_.offset);
        drop_what_was_used();
        if (const std::optional<std::string_view> block = next_block()) {
            read_the_block(text, *block);
            return true;
        }
        if (std::exchange(text_has_ended_, true))
            return false;
        const cbor::decode_result last = text.finish(buffer_);
        fault_of_the_text_ = last;
        return true;
    }

    /// Takes the bytes that the source has now, and waits only while it has none.
    [[nodiscard]] std::optional<std::string_view> next_block()
    {
        if (source_.peek() == std::istream::traits_type::eof()) {
            if (source_.bad())
                throw std::runtime_error{"the input failed"};
            return std::nullopt;
        }
        const std::streamsize count = source_.readsome(chunk_.data(), std::ssize(chunk_));
        return std::string_view{chunk_ | std::views::take(count)};
    }

    void drop_what_was_used()
    {
        if (used_ == 0)
            return;
        const std::span<const char> rest = std::span<const char>{buffer_}.subspan(used_);
        const std::size_t size_of_the_rest = rest.size();
        std::ranges::copy(rest, buffer_.begin());
        buffer_.resize(size_of_the_rest);
        dropped_ += used_;
        used_ = 0;
    }

    [[nodiscard]] bool more_bytes_come()
    {
        const std::optional<std::string_view> block = next_block();
        if (!block)
            return false;
        drop_what_was_used();
        buffer_.append_range(*block);
        return true;
    }

    std::istream &source_;
    plain_text other_text_;
    std::string_view wanted_;
    std::optional<lines_of_a_text> lines_;
    std::vector<char> buffer_;
    /// The last item that did not come from these tools, as they pass it.
    std::vector<char> foreign_;
    std::array<char, size_of_a_read> chunk_{};
    memory_for_an_item memory_;
    std::optional<cbor::edn_stream_parser> text_;
    cbor::decode_result fault_of_the_text_{};
    bool text_has_ended_ = false;
    bool format_is_known_ = false;
    std::size_t used_ = 0;
    std::size_t dropped_ = 0;
};

/// Every item up to the end of the input, for a tool that needs all of them at once.
[[nodiscard]] inline std::vector<std::vector<char>> all_items_of(item_reader &input)
{
    std::vector<std::vector<char>> items;
    while (const std::optional<std::span<const char>> item = input.next())
        items.emplace_back(std::from_range, *item);
    return items;
}

} // namespace typed

#endif
