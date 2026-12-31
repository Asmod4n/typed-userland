// du [folder...]: for each folder the bytes of all files below it. A file with several links counts once.
#include "files.hpp"
#include "tools.hpp"

#include <set>

namespace
{

using namespace typed;

struct sum {
    std::uint64_t allocated = 0;
    std::uint64_t size = 0;
};

void add_up(const arguments &given, record_writer &output)
{
    take_no_options(given);
    unread_files unread;
    std::set<std::pair<std::uint64_t, std::uint64_t>> counted;
    for (const std::string_view root : given.empty() ? arguments{"."} : given) {
        // The last one is the folder that is open, and the first one is the sum over the root.
        std::vector<sum> sums(1);
        walk(
            root,
            [&](const std::filesystem::path &file) {
                try {
                    const file_status status = status_of(file);
                    const bool is_a_folder = status.type == "folder";
                    if (is_a_folder)
                        sums.emplace_back();
                    if (!is_a_folder && status.links > 1 &&
                        !counted.emplace(status.device, status.inode).second)
                        return;
                    sums.back().allocated += status.allocated;
                    // As with GNU du, the size of a folder itself is no content.
                    if (status.type == "file" || status.type == "link")
                        sums.back().size += status.size;
                } catch (const std::system_error &error) {
                    unread.add("du", file, error.code());
                }
            },
            [&](const std::filesystem::path &folder) {
                const sum of_the_folder = sums.back();
                sums.pop_back();
                sums.back().allocated += of_the_folder.allocated;
                sums.back().size += of_the_folder.size;
                output.write_record(
                    records::usage{bytes_of(folder.native()), of_the_folder.allocated, of_the_folder.size});
            },
            [&](const std::filesystem::path &folder, const std::error_code &why) {
                unread.add("du", folder, why);
            });
    }
    unread.finish();
}

} // namespace

int typed::tools::du(const call &from)
{
    return run(role::source, from, add_up);
}
