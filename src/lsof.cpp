// lsof: every open file of every process, with its folder and its executable, from /proc. The files of other
// users are there for root only. A file that a process has only mapped is not there.
#include "files.hpp"
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

class file_lister
{
  public:
    explicit file_lister(record_writer &output) : output_{output} {}

    /// Writes nothing where the process has ended or belongs to another user.
    void write(const std::filesystem::path &process, std::int64_t id)
    {
        const held_folder held{process};
        if (!held.is_there())
            return;
        const std::filesystem::path folder = held.path();
        const std::filesystem::path files = folder_with_the_files(folder);
        std::string name = text_in(folder / "comm").value_or("");
        if (name.ends_with('\n'))
            name.pop_back();
        const std::string status = text_in(folder / "status").value_or("");
        const std::vector<std::string_view> ids = words_of(line_of(status, "Uid:").value_or(""));
        const std::optional<std::uint32_t> user_id =
            ids.size() > 1 ? number_from<std::uint32_t>(ids.at(1)) : std::nullopt;
        const records::open_file of_this_process{.process = id,
                                                 .process_name = bytes_of(name),
                                                 .user = user_id ? users_.of(*user_id) : std::nullopt,
                                                 .user_id = fixed(user_id),
                                                 .use = {},
                                                 .descriptor = {},
                                                 .reads = {},
                                                 .writes = {},
                                                 .target = {},
                                                 .deleted = {}};
        for (const auto &[file, use] : {std::pair{"cwd", use_of_a_file::working_folder}, std::pair{"root", use_of_a_file::root_folder},
                                        std::pair{"exe", use_of_a_file::executable}}) {
            records::open_file made = of_this_process;
            made.use = use;
            write_the_target(folder, files / file, made);
        }
        std::error_code is_hidden;
        for (std::filesystem::directory_iterator each{files / "fd", is_hidden}, end; each != end;
             each.increment(is_hidden)) {
            records::open_file made = of_this_process;
            made.use = use_of_a_file::descriptor;
            made.descriptor = fixed(number_from<std::uint32_t>(each->path().filename().string()));
            // The permissions of this link say how the file is open (proc_pid_fd(5)).
            std::error_code has_closed;
            const std::filesystem::perms permissions = each->symlink_status(has_closed).permissions();
            if (has_closed)
                continue;
            const auto has = [permissions](std::filesystem::perms which) {
                return (permissions & which) != std::filesystem::perms::none;
            };
            made.reads = {true, has(std::filesystem::perms::owner_read)};
            made.writes = {true, has(std::filesystem::perms::owner_write)};
            write_the_target(folder, each->path(), made);
        }
    }

  private:
    void write_the_target(const std::filesystem::path &process, const std::filesystem::path &link,
                          records::open_file &made)
    {
        const std::expected<target_of_a_process, std::error_code> target = target_in(process, link);
        // The file has closed, or the process has ended. A thread of the kernel has no executable.
        if (!target && (target.error() == std::errc::no_such_file_or_directory || target.error() == std::errc::no_such_process))
            return;
        if (target) {
            made.target = bytes_of(target->path.native());
            made.deleted = fixed(target->deleted);
        }
        output_.write_record(made);
    }

    record_writer &output_;
    known_names users_{name_of_the_user};
};

void list_the_open_files(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    file_lister lister{output};
    for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator{"/proc"})
        if (const auto id = number_from<std::int64_t>(entry.path().filename().string()))
            lister.write(entry.path(), *id);
}

} // namespace

int typed::tools::lsof(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, list_the_open_files);
}
