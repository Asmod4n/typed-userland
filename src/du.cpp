// du [file...]: for each folder the bytes of all files below it. A file with several links counts once, and so does
// a folder that is below two of the given ones.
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

void add_up(const arguments &words, record_writer &output)
{
    const arguments given = names_of_files(words);
    unread_files unread;
    std::set<std::pair<std::uint64_t, std::uint64_t>> counted;
    const arguments roots = given.empty() ? arguments{"."} : given;
    for (const std::string_view root : roots) {
        bool is_the_root = true;
        // The last one is the folder that is open, and the first one is the sum over the root.
        std::vector<sum> sums(1);
        walk(
            root,
            [&](const std::filesystem::path &file, const file_status &status, const auto &) {
                const bool is_a_folder = status.type == "folder";
                const bool stands_alone = std::exchange(is_the_root, false) && !is_a_folder;
                const bool can_come_again = roots.size() > 1 || (!is_a_folder && status.links > 1);
                if (can_come_again && !counted.emplace(status.device, status.inode).second)
                    return false;
                if (is_a_folder)
                    sums.emplace_back();
                // As with GNU du, the size of a folder itself is no content.
                const bool has_content = status.type == "file" || status.type == "link";
                sums.back().allocated += status.allocated;
                sums.back().size += has_content ? status.size : 0;
                if (stands_alone)
                    output.write_record(records::usage{bytes_of(file.native()), sums.back().allocated, sums.back().size});
                return true;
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
