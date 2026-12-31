// stat file...: the record of each file.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void give_the_status(const arguments &given, record_writer &output)
{
    take_no_options(given);
    if (given.empty())
        throw std::invalid_argument{"use: stat file..."};
    file_writer writer{"stat", output};
    for (const std::string_view file : given)
        writer.write(file);
    writer.unread().finish();
}

} // namespace

int typed::tools::stat(const call &from)
{
    return run(role::source, from, give_the_status);
}
