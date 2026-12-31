// sort [-r] field: the records in the order of a field, byte for byte. Records without the field stand last.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// Both point into one of the items, which stay where they are until the end.
struct row {
    std::optional<owned_value> key;
    std::span<const char> item;
};

void sort_the_records(const arguments &given, record_writer &output)
{
    const bool reversed = !given.empty() && given.front() == "-r";
    if (given.size() != (reversed ? 2U : 1U) || given.back().starts_with('-'))
        throw std::invalid_argument{"use: sort [-r] field"};
    const field_name name{given.back()};

    item_reader input{std::cin};
    const std::vector<std::vector<char>> items = all_items_of(input);
    std::vector<row> rows;
    rows.reserve(items.size());
    for (const std::vector<char> &item : items)
        rows.push_back({name.find_in(item), item});

    const auto without_the_field =
        std::ranges::stable_partition(rows, [](const row &each) { return each.key.has_value(); });
    if (!rows.empty() && without_the_field.begin() == rows.begin())
        name.throw_that_no_record_has_it();
    std::ranges::stable_sort(
        rows.begin(), without_the_field.begin(), [reversed](const row &left, const row &right) {
            const std::strong_ordering order = order_of(left.key.value().held, right.key.value().held);
            return reversed ? order > 0 : order < 0;
        });
    for (const row &each : rows)
        output.write(each.item);
}

} // namespace

int typed::tools::sort(const call &from)
{
    return run(role::filter, from, sort_the_records, "-r", places::of_one_field);
}
