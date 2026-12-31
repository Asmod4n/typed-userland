// shuf: the records in an order by chance.
#include "tool.hpp"
#include "tools.hpp"

#include <random>

namespace
{

using namespace typed;

void mix(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    item_reader input{std::cin};
    items_of_records items = all_items_of(input);
    std::random_device chance;
    std::ranges::shuffle(items, chance);
    for (const std::vector<char> &item : items)
        output.write(item);
}

} // namespace

int typed::tools::shuf(const call &from)
{
    return run(role::filter, from, mix);
}
