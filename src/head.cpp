// head [-n count]: the first records.
#include "count.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void pass_the_first(const arguments &given, record_writer &output)
{
    const std::uint64_t count = count_from(given);
    item_reader input{std::cin};
    for (std::uint64_t passed = 0; passed < count; ++passed) {
        const std::optional<std::span<const char>> item = input.next();
        if (!item)
            return;
        output.write(*item);
    }
}

} // namespace

int typed::tools::head(const call &from)
{
    return run(role::filter, from, pass_the_first, "-n");
}
