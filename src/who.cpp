// who: every login.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void list_the_logins(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const std::optional<std::vector<login>> logins = every_login();
    if (!logins)
        throw std::runtime_error{"this system keeps no list of the logins (utmp), so nobody can say who is there"};
    for (const login &each : *logins)
        output.write_record(
            records::login{bytes_of(each.user), bytes_of(each.terminal), bytes_of(each.host), each.since});
}

} // namespace

int typed::tools::who(const call &from)
{
    return run(role::source, from, list_the_logins);
}
