// values field...: only the values of these fields, for a shell. Each value ends with a zero byte, because a
// name of a file can hold every other one: `while IFS= read -r -d '' name`, `read -z` in fish, `xargs -0`. A
// record without a field gives an empty value, so that the count stays the same for each record.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void give_the_values(const arguments &given, record_writer &)
{
    if (given.empty() ||
        std::ranges::any_of(given, [](std::string_view argument) { return argument.starts_with('-'); }))
        throw std::invalid_argument{"use: values field..."};
    const std::vector<field_name> names(given.begin(), given.end());
    std::vector<bool> came(names.size());
    const bool a_person_reads = destination_of(output::results) == destination::terminal;
    bool a_record_came = false;
    item_reader input{std::cin};
    while (const std::optional<std::span<const char>> item = input.next()) {
        a_record_came = true;
        for (const auto &[name, the_field_came] : std::views::zip(names, came)) {
            const std::optional<any_item> field = name.find_in(*item);
            the_field_came = the_field_came || field.has_value();
            const std::string text = field.transform(text_for_a_shell).value_or("");
            if (a_person_reads)
                std::println(std::cout, "{}", made_safe(text));
            else
                std::cout << text << '\0';
        }
        std::cout.flush();
        if (!std::cout)
            throw std::runtime_error{"the output failed"};
    }
    for (const auto &[name, the_field_came] : std::views::zip(names, came))
        if (a_record_came && !the_field_came)
            name.throw_that_no_record_has_it();
}

} // namespace

int typed::tools::values(const call &from)
{
    return run(role::display, from, give_the_values);
}
