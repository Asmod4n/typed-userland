// find [folder...]: the record of each folder and of each file below it. `where` chooses.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void find_every_file(const arguments &given, record_writer &output)
{
    take_no_options(given);
    file_writer writer{"find", output};
    for (const std::string_view root : given.empty() ? arguments{"."} : given)
        walk(
            root, [&](const std::filesystem::path &file) { writer.write(file); }, [](const auto &) {},
            [&](const std::filesystem::path &folder, const std::error_code &why) {
                writer.unread().add("find", folder, why);
            });
    writer.unread().finish();
}

} // namespace

int typed::tools::find(const call &from)
{
    return run(role::source, from, find_every_file);
}
