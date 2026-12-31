// tac: the records from the last to the first.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void turn_around(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    item_reader input{std::cin};
    for (const std::vector<char> &item : all_items_of(input) | std::views::reverse)
        output.write(item);
}

} // namespace

int typed::tools::tac(const call &from)
{
    return run(role::filter, from, turn_around);
}
