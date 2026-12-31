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
    std::vector<field_name> names;
    for (const std::string_view argument : given) {
        field_name name{argument};
        // A field that stands twice in the arguments is one field.
        if (std::ranges::none_of(names, [&](const field_name &known) { return are_equal(known.key(), name.key()); }))
            names.push_back(std::move(name));
    }
    const std::string shape = text_of_the_shape(
        std::vector<value>(std::from_range, names | std::views::transform(&field_name::key)));
    std::vector<bool> came(names.size());
    bool a_record_came = false;
    item_reader input{std::cin};
    while (const std::optional<std::span<const char>> item = input.next()) {
        a_record_came = true;
        std::vector<owned_value> kept;
        for (const auto &[name, the_field_came] : std::views::zip(names, came)) {
            std::optional<owned_value> field = name.find_in(*item);
            the_field_came = the_field_came || field.has_value();
            kept.push_back(std::move(field).value_or(owned_value{}));
        }
        output.write_fields(0, shape,
                            std::vector<value>(std::from_range, kept | std::views::transform(&owned_value::held)));
    }
    for (const auto &[name, the_field_came] : std::views::zip(names, came))
        if (a_record_came && !the_field_came)
            name.throw_that_no_record_has_it();
}

} // namespace

int typed::tools::cut(const call &from)
{
    return run(role::filter, from, keep_the_fields, {}, places::of_fields_only);
}
