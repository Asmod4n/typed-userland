// ls [--color=auto] [folder]: every entry with every field, in the order of the bytes of the names. The
// receiver chooses.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// Most distributions have `alias ls='ls --color=auto'`. It asks for colours on a terminal, and a record has
/// none.
constexpr std::string_view option_of_the_alias = "--color=auto";

void list(arguments given, record_writer &output)
{
    // The alias puts its option in front, and a name can be equal to it.
    if (!given.empty() && given.front() == option_of_the_alias)
        given.erase(given.begin());
    given = names_of_files(given);
    if (given.size() > 1)
        throw std::invalid_argument{"use: ls [folder]"};
    std::vector<std::filesystem::path> files;
    for (const std::filesystem::directory_entry &found :
         std::filesystem::directory_iterator{given.empty() ? std::string_view{"."} : given.front()})
        files.push_back(given.empty() ? found.path().filename() : found.path());
    std::ranges::sort(files);
    file_writer writer{"ls", output};
    for (const std::filesystem::path &file : files)
        writer.write(file);
    writer.unread().finish();
}

} // namespace

int typed::tools::ls(const call &from)
{
    return run(role::source, from, list, option_of_the_alias);
}
