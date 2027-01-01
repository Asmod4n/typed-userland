// find [folder...]: the record of each folder and of each file below it. `where` chooses.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void find_every_file(const arguments &words, record_writer &output)
{
    const arguments given = names_of_files(words);
    file_writer writer{"find", output};
    for (const std::string_view root : given.empty() ? arguments{"."} : given)
        walk(
            root,
            [&](const std::filesystem::path &file, const file_status &status, const auto &read_the_link) {
                writer.write(file, status, read_the_link);
                return true;
            },
            [](const auto &) {},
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
