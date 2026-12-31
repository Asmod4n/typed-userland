// wc: the count of the records and of their bytes. wc file...: lines, words and bytes of each file of text.
#include "files.hpp"
#include "tools.hpp"

#include <fstream>

namespace
{

using namespace typed;

constexpr std::string_view white_space = " \t\n\v\f\r";

/// A word ends at a white space of ASCII.
records::count_of_a_file count_in(const std::string &path)
{
    std::ifstream file{path, std::ios::binary};
    if (!file)
        throw std::system_error{errno, std::generic_category(), path};
    records::count_of_a_file counted{bytes_of(path), 0, 0, 0};
    std::array<char, size_of_a_read> chunk{};
    bool in_a_word = false;
    while (file) {
        file.read(chunk.data(), std::ssize(chunk));
        for (const char each : chunk | std::views::take(file.gcount())) {
            const bool ends_a_word = white_space.contains(each);
            counted.words += !ends_a_word && !in_a_word ? 1U : 0U;
            counted.lines += each == '\n' ? 1U : 0U;
            ++counted.bytes;
            in_a_word = !ends_a_word;
        }
    }
    if (file.bad())
        throw std::system_error{std::make_error_code(std::errc::io_error), path};
    return counted;
}

void count(const arguments &given, record_writer &output)
{
    take_no_options(given);
    if (given.empty()) {
        records::count_of_records counted{0, 0};
        item_reader input{std::cin};
        while (const std::optional<std::span<const char>> item = input.next()) {
            ++counted.records;
            counted.bytes += item->size();
        }
        return output.write_record(counted);
    }
    unread_files unread;
    for (const std::string_view file : given) {
        const std::string path{file};
        try {
            output.write_record(count_in(path));
        } catch (const std::system_error &error) {
            unread.add("wc", path, error.code());
        }
    }
    unread.finish();
}

} // namespace

int typed::tools::wc(const call &from)
{
    return run(!from.given.empty() ? role::source : role::filter, from, count);
}
