// ls [--color=auto] [name...]: the files that are named, then every entry of the folders that are named. All have every
// field and stand in the order of the bytes of the names. The receiver chooses.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// Most distributions have `alias ls='ls --color=auto'`. It asks for colours on a terminal, and a record has
/// none.
constexpr std::string_view option_of_the_alias = "--color=auto";

/// The paths in the order of their bytes. Where the folder cannot be read to its end, they are the ones before the fault.
std::vector<std::filesystem::path> entries_of(std::string_view folder, unread_files &unread)
{
    std::vector<std::filesystem::path> files;
    try {
        for (const std::filesystem::directory_entry &found : std::filesystem::directory_iterator{folder})
            files.push_back(folder == "." ? found.path().filename() : found.path());
    } catch (const std::system_error &error) {
        unread.add("ls", folder, error.code());
    }
    std::ranges::sort(files);
    return files;
}

void list(arguments given, record_writer &output)
{
    // The alias puts its option in front, and a name can be equal to it.
    if (!given.empty() && given.front() == option_of_the_alias)
        given.erase(given.begin());
    given = names_of_files(given);
    if (given.empty())
        given.push_back(".");
    std::ranges::sort(given);
    // A link to a folder stands for the folder. A link that leads to nothing, or to itself, is an entry of its own. What
    // nobody may look at goes to the folders, because opening it gives the error.
    const auto folders = std::ranges::stable_partition(given, [](std::string_view name) {
        std::error_code why;
        const std::filesystem::file_type type = std::filesystem::status(name, why).type();
        return type == std::filesystem::file_type::none ? why == std::errc::too_many_symbolic_link_levels
                                                        : type != std::filesystem::file_type::directory;
    });
    file_writer writer{"ls", output};
    for (const std::string_view file : std::ranges::subrange{given.begin(), folders.begin()})
        writer.write(file);
    for (const std::string_view folder : folders) {
        for (const std::filesystem::path &file : entries_of(folder, writer.unread()))
            writer.write(file);
    }
    writer.unread().finish();
}

} // namespace

int typed::tools::ls(const call &from)
{
    return run(role::source, from, list, option_of_the_alias);
}
