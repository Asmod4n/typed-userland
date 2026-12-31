// The one program. A link with the name of a tool runs this tool: a link to the program. the name of the
// program and `ls` runs it with the switch on, for this command only.
#include "tools.hpp"

namespace
{

using namespace typed;

struct tool {
    std::string_view name;
    int (*runs)(const call &);
};

constexpr std::array every_tool{
    tool{"cut", tools::cut},
    tool{"df", tools::df},
    tool{"du", tools::du},
    tool{"env", tools::env},
    tool{"find", tools::find},
    tool{"head", tools::head},
    tool{"id", tools::id},
    tool{"ls", tools::ls},
    tool{"printenv", tools::printenv},
    tool{"ps", tools::ps},
    tool{"show", tools::show},
    tool{"shuf", tools::shuf},
    tool{"sort", tools::sort},
    tool{"stat", tools::stat},
    tool{"tac", tools::tac},
    tool{"tail", tools::tail},
    tool{"tuql", tools::tuql},
    tool{"uname", tools::uname},
    tool{"uniq", tools::uniq},
    tool{"values", tools::values},
    tool{"wc", tools::wc},
    tool{"where", tools::where},
    tool{"who", tools::who},
    tool{"b2sum", tools::digest},
    tool{"date", tools::date},
    tool{"findmnt", tools::from_json},
    tool{"free", tools::free},
    tool{"git", tools::git},
    tool{"ip", tools::from_json},
    tool{"journalctl", tools::from_json},
    tool{"lsblk", tools::from_json},
    tool{"lscpu", tools::from_json},
    tool{"md5sum", tools::digest},
    tool{"sha1sum", tools::digest},
    tool{"sha224sum", tools::digest},
    tool{"sha256sum", tools::digest},
    tool{"sha384sum", tools::digest},
    tool{"sha512sum", tools::digest},
    tool{"ss", tools::ss},
    tool{"systemctl", tools::from_json},
    tool{"top", tools::top},
    tool{"lsmod", tools::lsmod},
    tool{"lsof", tools::lsof},
    tool{"lspci", tools::lspci},
    tool{"lsusb", tools::lsusb},
    tool{"vmstat", tools::vmstat},
    tool{"uptime", tools::uptime},
};

int run_the_tool(int argc, char **argv)
{
    const arguments all(std::from_range, std::views::counted(argv, argc));
    if (all.empty())
        throw std::invalid_argument{"a program needs its name as the first argument"};
    const auto tool_with = [](std::string_view name) {
        return std::ranges::find(every_tool, name, &tool::name);
    };

    const std::string own_name = std::filesystem::path{all.front()}.filename().string();
    if (const auto named = tool_with(own_name); named != every_tool.end())
        return named->runs({named->name, arguments(std::from_range, all | std::views::drop(1)), argv, false});
    if (all.size() > 1)
        if (const auto named = tool_with(all.at(1)); named != every_tool.end())
            return named->runs(
                {named->name, arguments(std::from_range, all | std::views::drop(2)), std::next(argv), true});

    std::string names;
    for (const tool &each : every_tool)
        names += std::format(" {}", each.name);
    throw std::invalid_argument{
        std::format("use: " PROGRAM_NAME " tool [argument...]; the tools are{}", names)};
}

} // namespace

int main(int argc, char **argv)
{
    try {
        try {
            return run_the_tool(argc, argv);
        } catch (const std::exception &error) {
            write_fault({.error = error.what(), .tool = PROGRAM_NAME, .path = {}});
            return exit_code_of_an_error;
        }
    } catch (...) {
        return exit_code_of_an_error;
    }
}
