// show: the records as text, files as with ls -l. show field...: a table of these fields. show --all: a table
// of every field. show --raw: the diagnostic notation of CBOR.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void show_raw(item_reader &input)
{
    bool has_written = false;
    while (const std::optional<std::span<const char>> item = input.next()) {
        if (std::exchange(has_written, true))
            print_as_edn(std::cout, *item);
        else
            print_as_edn(std::cout, with_the_tag(*item));
        std::cout.flush();
    }
    if (!has_written)
        print_as_edn(std::cout, no_records);
}

void show_the_items(const arguments &given, record_writer &)
{
    item_reader input{std::cin};
    if (given == arguments{"--raw"})
        return show_raw(input);
    const bool all = given == arguments{"--all"};
    if (!all &&
        std::ranges::any_of(given, [](std::string_view argument) { return argument.starts_with('-'); }))
        throw std::invalid_argument{"use: show [field...], show --all or show --raw"};
    const items_of_records items = all_items_of(input);
    if (items.empty())
        return;
    if (all)
        show_every_field(std::cout, items);
    else if (given.empty())
        show_as_usual(std::cout, items);
    else
        show_the_fields(std::cout, items, given);
}

} // namespace

int typed::tools::show(const call &from)
{
    return run(role::display, from, show_the_items);
}
