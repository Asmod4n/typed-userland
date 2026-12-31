// uname: the names of this system.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void give_the_names(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const name_of_the_system found = ask_for_the_name_of_the_system();
    output.write_record(
        records::system{found.system, found.node, found.release, found.version, found.machine});
}

} // namespace

int typed::tools::uname(const call &from)
{
    return run(role::source, from, give_the_names);
}
