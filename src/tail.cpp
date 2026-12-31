// tail [-n count]: the last records.
#include "count.hpp"
#include "tools.hpp"

#include <deque>

namespace
{

using namespace typed;

void pass_the_last(const arguments &given, record_writer &output)
{
    const std::uint64_t count = count_from(given);
    std::deque<std::vector<char>> last;
    item_reader input{std::cin};
    while (const std::optional<std::span<const char>> item = input.next()) {
        last.emplace_back(std::from_range, *item);
        if (last.size() > count)
            last.pop_front();
    }
    for (const std::vector<char> &item : last)
        output.write(item);
}

} // namespace

int typed::tools::tail(const call &from)
{
    return run(role::filter, from, pass_the_last, "-n");
}
