// uniq [field...]: of records that follow each other and are equal, the first. They are equal in every byte,
// or in the fields that are named.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

bool both_are_equal(const std::optional<owned_value> &left, const std::optional<owned_value> &right)
{
    if (!left || !right)
        return left.has_value() == right.has_value();
    return are_equal(left->held, right->held);
}

void drop_the_repeated(const arguments &given, record_writer &output)
{
    take_no_options(given);
    const std::vector<field_name> names(given.begin(), given.end());
    std::vector<const field_name *> not_found(std::from_range, names | std::views::transform([](const field_name &name) {
                                                                   return &name;
                                                               }));
    bool a_record_came = false;
    std::vector<char> last;
    item_reader input{std::cin};
    while (const std::optional<std::span<const char>> item = input.next()) {
        a_record_came = true;
        std::erase_if(not_found, [&](const field_name *name) { return name->find_in(*item).has_value(); });
        const bool is_repeated =
            !last.empty() &&
            (names.empty() ? std::ranges::equal(last, *item)
                           : std::ranges::all_of(names, [&](const field_name &name) {
                                 return both_are_equal(name.find_in(last), name.find_in(*item));
                             }));
        if (is_repeated)
            continue;
        output.write(*item);
        last.assign_range(*item);
    }
    if (a_record_came && !not_found.empty())
        not_found.front()->throw_that_no_record_has_it();
}

} // namespace

int typed::tools::uniq(const call &from)
{
    return run(role::filter, from, drop_the_repeated, {}, places::of_fields_or_an_output);
}
