// env: every variable of the environment. With arguments it starts a program, and that is work for the GNU
// tool.
#include "files.hpp"
#include "secrets.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void list_the_variables(const arguments &given, record_writer &output)
{
    const secret_finder secrets = finder_with_the_list_of_this_system();
    for (const std::string &each : every_variable_of_the_environment()) {
        const std::string_view all{each};
        const std::size_t name = std::ranges::min(all.find('='), all.size());
        const std::string_view held = all.substr(std::ranges::min(name + 1, all.size()));
        // An entry with no `=` is no variable with an empty value.
        std::optional<guarded_text> value;
        if (all.contains('='))
            value = guarded(secrets.variable(all.substr(0, name), held), !given.empty());
        output.write_record(records::variable{bytes_of(each).first(name), std::move(value)});
    }
}

} // namespace

int typed::tools::env(const call &from)
{
    const bool is_for_records = from.given.empty() || from.given == arguments{option_for_secrets};
    return run(is_for_records ? role::source : role::original, from, list_the_variables, option_for_secrets);
}
