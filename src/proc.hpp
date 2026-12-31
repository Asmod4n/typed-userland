// Reads the texts of the kernel under /proc.
#ifndef TYPED_PROC_HPP
#define TYPED_PROC_HPP

#include "amounts.hpp"
#include "record.hpp"

#include <filesystem>
#include <fstream>
#include <sstream>

namespace typed
{

/// The whole text of a file in /proc, or nothing where the process has ended or is hidden.
[[nodiscard]] inline std::optional<std::string> text_in(const std::filesystem::path &path)
{
    std::ifstream file{path, std::ios::binary};
    std::ostringstream text;
    if (!file)
        return std::nullopt;
    if (file.peek() == std::ifstream::traits_type::eof())
        return file.bad() ? std::nullopt : std::optional<std::string>{std::in_place};
    text << file.rdbuf();
    if (!text || file.bad())
        return std::nullopt;
    return text.str();
}

/// The rest of the line that starts with `name`.
[[nodiscard]] inline std::optional<std::string_view> line_of(std::string_view text, std::string_view name)
{
    for (const auto part : text | std::views::split('\n')) {
        const std::string_view each{part};
        if (each.starts_with(name))
            return each.substr(name.size());
    }
    return std::nullopt;
}

[[nodiscard]] inline std::vector<std::string_view> words_of(std::string_view text)
{
    constexpr std::string_view white_space = " \t\n";
    std::vector<std::string_view> words;
    for (std::size_t first = text.find_first_not_of(white_space); first != std::string_view::npos;
         first = text.find_first_not_of(white_space)) {
        text.remove_prefix(first);
        words.push_back(text.substr(0, text.find_first_of(white_space)));
        text.remove_prefix(words.back().size());
    }
    return words;
}

[[nodiscard]] inline std::int64_t number_in(std::string_view word)
{
    if (const std::optional<std::int64_t> number = number_from<std::int64_t>(word))
        return *number;
    throw std::runtime_error{std::format("{:?} in /proc is no number", word)};
}

/// The number behind `name`, such as the one of `rchar: 5`.
[[nodiscard]] inline std::optional<std::uint64_t> number_behind(std::string_view text, std::string_view name)
{
    const std::vector<std::string_view> words = words_of(line_of(text, name).value_or(""));
    return words.empty() ? std::nullopt : number_from<std::uint64_t>(words.front());
}

/// The same for a size, which the kernel gives in units of 1024 bytes: `VmSwap:  12 kB`.
[[nodiscard]] inline std::optional<std::uint64_t> bytes_behind(std::string_view text, std::string_view name)
{
    constexpr std::uint64_t bytes_in_a_unit = 1024;
    return number_behind(text, name).transform([](std::uint64_t units) {
        return product_of(units, bytes_in_a_unit);
    });
}

} // namespace typed

#endif
