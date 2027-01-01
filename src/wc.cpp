// wc: the count of the records and of their bytes. wc file...: lines, words and bytes of each file of text.
#include "files.hpp"
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// The language of the user decides there which characters make a word, and a pipe can be read only once.
records::count_of_a_file count_of_the_original(const std::string &path)
{
    // Behind a folder, `-` is a file and not the input.
    const std::string file = std::filesystem::path{"."} / path;
    running_original original{"wc", {"--lines", "--words", "--bytes", "--", file}};
    std::string line;
    std::getline(original.output(), line);
    const std::vector<std::string_view> words = words_of(line);
    const auto number_at = [&words](std::size_t place) {
        const std::optional<std::uint64_t> number =
            place < words.size() ? number_from<std::uint64_t>(words.at(place)) : std::nullopt;
        return number ? *number : throw std::runtime_error{"wc gave a line without its numbers"};
    };
    const records::count_of_a_file counted{bytes_of(path), number_at(0), number_at(1), number_at(2)};
    original.finish();
    return counted;
}

/// Every language agrees on the words of a text that has only the letters, digits and signs of ASCII. Each
/// other text goes to the original.
records::count_of_a_file count_in(const std::string &path)
{
    constexpr std::string_view white_space = " \t\n\v\f\r";
    std::ifstream file = opened(path);
    if (!std::filesystem::is_regular_file(path))
        return count_of_the_original(path);
    records::count_of_a_file counted{bytes_of(path), 0, 0, 0};
    std::array<char, size_of_a_read> chunk{};
    bool in_a_word = false;
    while (file) {
        file.read(chunk.data(), std::ssize(chunk));
        bool is_known = true;
        for (const char each : chunk | std::views::take(file.gcount())) {
            const bool ends_a_word = white_space.contains(each);
            is_known = is_known && (ends_a_word || (each > ' ' && each <= '~'));
            counted.words += !ends_a_word && !in_a_word ? 1U : 0U;
            counted.lines += each == '\n' ? 1U : 0U;
            ++counted.bytes;
            in_a_word = !ends_a_word;
        }
        if (!is_known)
            return count_of_the_original(path);
    }
    if (file.bad())
        throw std::system_error{std::make_error_code(std::errc::io_error), path};
    return counted;
}

void count(const arguments &words, record_writer &output)
{
    const arguments given = names_of_files(words);
    if (given.empty()) {
        records::count_of_records counted{0, 0};
        item_reader input{std::cin};
        while (const std::optional<std::span<const char>> item = input.next()) {
            ++counted.records;
            counted.bytes += item->size();
        }
        return output.write_record(counted);
    }
    for_each_file("wc", given, [&output](const std::string &path) { output.write_record(count_in(path)); });
}

} // namespace

int typed::tools::wc(const call &from)
{
    const bool names_files = !from.given.empty() && !has_an_option_before_the_names(from.given, {});
    return run(names_files ? role::source : role::filter, from, count);
}
