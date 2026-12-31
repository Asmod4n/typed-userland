// The lines of a plain text, each as a record.
#ifndef TYPED_LINES_HPP
#define TYPED_LINES_HPP

#include "shapes.hpp"

#include <simdutf.h>

#include <cstddef>
#include <cstdint>
#include <span>
#include <stdexcept>
#include <string>
#include <string_view>
#include <vector>

namespace typed
{

/// A text that nobody has checked for UTF-8. It points into the text that it was made of.
[[nodiscard]] inline text_or_bytes text_in_utf_8(std::string_view text)
{
    if (simdutf::validate_utf8(text))
        return text;
    return std::as_bytes(std::span{text});
}

/// Takes a text in blocks and makes a record of each line that is whole. Where the caller wants only the lines that
/// hold a part, most of the others get no record. The caller still asks each record, so a line too many does no harm.
class lines_of_a_text
{
  public:
    explicit lines_of_a_text(std::string_view wanted) : wanted_{wanted} {}

    void write(std::vector<char> &into, std::string_view block)
    {
        while (true) {
            if (begun_.empty())
                block = without_the_lines_that_nobody_wants(block);
            const std::size_t end = block.find('\n');
            if (end == std::string_view::npos)
                break;
            const std::string_view rest_of_the_line = block.substr(0, end);
            if (begun_.empty()) {
                put(into, rest_of_the_line);
            } else {
                begin(rest_of_the_line);
                finish(into);
            }
            block.remove_prefix(end + 1);
        }
        begin(block);
    }

    /// The last line can have no end.
    void finish(std::vector<char> &into)
    {
        if (begun_.empty())
            return;
        put(into, begun_);
        begun_.clear();
    }

  private:
    /// The last line can go on in the next block, so it stays.
    [[nodiscard]] std::string_view without_the_lines_that_nobody_wants(std::string_view block)
    {
        if (wanted_.empty())
            return block;
        const std::string_view before = block.substr(0, block.find(wanted_));
        const auto last_end = std::ranges::find_last(before, '\n');
        if (last_end.empty())
            return block;
        const std::string_view passed{before.begin(), std::ranges::next(last_end.begin())};
        number_ += std::bit_cast<std::uint64_t>(std::ranges::count(passed, '\n'));
        block.remove_prefix(passed.size());
        return block;
    }

    /// A receiver takes no item larger than 1 MiB, and the other field and the tags stand in it too.
    static constexpr std::size_t greatest_size = 960UZ * 1024UZ;

    void begin(std::string_view part)
    {
        if (part.size() > greatest_size - begun_.size())
            throw std::runtime_error{"the input has a line longer than 960 KiB"};
        begun_ += part;
    }
    void put(std::vector<char> &into, std::string_view line)
    {
        check_the_format<records::line_of_a_text>();
        cbor::schema::encode(into,
                             records::line_of_a_text{.number = ++number_, .text = text_in_utf_8(line)});
    }

    std::string_view wanted_;
    std::string begun_;
    std::uint64_t number_ = 0;
};

} // namespace typed

#endif
