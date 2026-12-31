// id: this user, with one record for each group.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void list_the_groups(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const identity self = identity_of_this_process();
    const std::optional<std::string> user = name_of_the_user(self.user_id);
    output.write_record(
        records::membership{self.user_id, user, self.group_id, name_of_the_group(self.group_id), true});
    for (const std::uint32_t group : self.other_groups)
        if (group != self.group_id)
            output.write_record(
                records::membership{self.user_id, user, group, name_of_the_group(group), false});
}

} // namespace

int typed::tools::id(const call &from)
{
    return run(role::source, from, list_the_groups);
}
