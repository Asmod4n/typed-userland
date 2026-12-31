// cut field...: records that hold only these fields, in this order. The name of a field is the argument.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void keep_the_fields(const arguments &given, record_writer &output)
{
    take_no_options(given);
    if (given.empty())
        throw std::invalid_argument{"use: cut field..."};
    std::vector<bool> came(given.size());
    const std::vector<field_name> names(given.begin(), given.end());
    bool a_record_came = false;
    item_reader input{std::cin};
    while (const std::optional<std::span<const char>> item = input.next()) {
        a_record_came = true;
        record kept;
        for (const auto &[name, the_field_came] : std::views::zip(names, came))
            if (const std::optional<any_item> field = name.find_in(*item)) {
                if (!kept.find(name.key()))
                    kept.try_emplace(name.key(), *field);
                the_field_came = true;
            }
        output.write_fields(kept);
    }
    for (const auto &[name, the_field_came] : std::views::zip(names, came))
        if (a_record_came && !the_field_came)
            name.throw_that_no_record_has_it();
}

} // namespace

int typed::tools::cut(const call &from)
{
    return run(role::filter, from, keep_the_fields);
}
