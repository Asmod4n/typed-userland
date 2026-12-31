// The record of a file, which ls, stat and find give, and the walk through a tree of folders.
#ifndef TYPED_FILES_HPP
#define TYPED_FILES_HPP

#include "tool.hpp"

#include <cerrno>
#include <fstream>
#include <map>

namespace typed
{

[[nodiscard]] inline bytes bytes_of(const std::string &text)
{
    return std::as_bytes(std::span{text});
}

/// Asks the system once for each number.
class known_names
{
  public:
    using source = std::optional<std::string> (*)(std::uint32_t);
    explicit known_names(source ask) : ask_{ask} {}

    [[nodiscard]] std::optional<std::string_view> of(std::uint32_t id)
    {
        auto known = known_.find(id);
        if (known == known_.end())
            known = known_.emplace(id, ask_(id)).first;
        return known->second;
    }

  private:
    source ask_;
    std::map<std::uint32_t, std::optional<std::string>> known_;
};

/// One file that cannot be read is a message, and the work goes on. The end is an error then.
class unread_files
{
  public:
    void add(std::string_view tool, const std::filesystem::path &file, const std::error_code &why)
    {
        add(tool, file, why.message());
    }
    void add(std::string_view tool, const std::filesystem::path &file, const std::string &why)
    {
        write_fault({.error = why, .tool = tool, .path = bytes_of(file.native())});
        ++count_;
    }
    void finish() const
    {
        if (count_ != 0)
            throw std::runtime_error{std::format("{} could not be read whole", count_)};
    }

  private:
    std::size_t count_ = 0;
};

class file_writer
{
  public:
    file_writer(std::string_view tool, record_writer &output) : tool_{tool}, output_{output} {}

    void write(const std::filesystem::path &file)
    {
        try {
            write(file, status_of(file), [&file] { return std::filesystem::read_symlink(file); });
        } catch (const std::system_error &error) {
            // A file can end between the list and this question.
            unread_.add(tool_, file, error.code());
        }
    }

    /// `read_the_link` gives the target where the file is a link.
    template <class ReadTheLink>
    void write(const std::filesystem::path &file, const file_status &status, const ReadTheLink &read_the_link)
    {
        try {
            const std::filesystem::path target =
                status.type == "link" ? read_the_link() : std::filesystem::path{};
            const std::filesystem::path name = file.has_filename() ? file.filename() : file;
            output_.write_record(records::file{
                .path = bytes_of(file.native()),
                .name = bytes_of(name.native()),
                .type = word_from<kind_of_a_file>(status.type).value_or(kind_of_a_file::unknown),
                .hidden = name.native().starts_with('.') && name != "." && name != "..",
                .permissions = status.permissions,
                .user = users_.of(status.user_id),
                .group = groups_.of(status.group_id),
                .user_id = status.user_id,
                .group_id = status.group_id,
                .size = status.size,
                .allocated = status.allocated,
                .links = status.links,
                .inode = status.inode,
                .device = status.device,
                .modified = fixed(status.modified),
                .accessed = fixed(status.accessed),
                .changed = fixed(status.changed),
                .created = fixed(status.created),
                .target = target.empty() ? std::nullopt : std::optional<bytes>{bytes_of(target.native())},
            });
            if (status.has_a_time_that_does_not_fit)
                unread_.add(tool_, file, "a time of this file lies outside of the years 1678 to 2261");
        } catch (const std::system_error &error) {
            unread_.add(tool_, file, error.code());
        }
    }

    [[nodiscard]] unread_files &unread() noexcept { return unread_; }

  private:
    std::string_view tool_;
    record_writer &output_;
    known_names users_{name_of_the_user};
    known_names groups_{name_of_the_group};
    unread_files unread_;
};

/// Opens a file for its bytes. A folder is an error here and not at the first read, which has no words for
/// it.
[[nodiscard]] inline std::ifstream opened(const std::string &path)
{
    if (std::filesystem::is_directory(path))
        throw std::system_error{std::make_error_code(std::errc::is_a_directory), path};
    std::ifstream file{path, std::ios::binary};
    if (!file)
        throw std::system_error{errno, std::generic_category(), path};
    return file;
}

/// Does the work for each file. One that cannot be read is an error record, and the others go on.
template <class Work> void for_each_file(std::string_view tool, const arguments &files, const Work &work)
{
    unread_files unread;
    for (const std::string_view file : files) {
        const std::string path{file};
        try {
            work(path);
        } catch (const std::system_error &error) {
            unread.add(tool, path, error.code());
        }
    }
    unread.finish();
}

/// Calls `entry(path, status, read_the_link)` for the root and for each file below it, and `end_of_a_folder(path)`
/// behind the last file of each folder. It follows no link. `entry` says whether the walk goes into the folder.
/// `failed(path, why)` gets each file and folder that cannot be read.
///
/// Each question goes to the open folder and never to a whole path. So nobody can put a link in the way between two
/// questions, and a path can be longer than the kernel takes.
template <class Entry, class End, class Failed>
void walk(const std::filesystem::path &root, const Entry &entry, const End &end_of_a_folder,
          const Failed &failed)
{
    /// Every process may have more open files than this.
    constexpr std::size_t most_open_folders = 32;
    struct step {
        std::filesystem::path path;
        open_folder folder;
    };
    std::vector<step> steps;
    const auto may_be_no_folder = [](const std::error_code &why) {
        return why == std::errc::not_a_directory || why == std::errc::too_many_symbolic_link_levels;
    };
    // The folder is open before anybody asks for its status, so the record and the files below are of the same one.
    const auto enter = [&](std::filesystem::path path, const auto &open, const auto &status, const auto &target,
                           bool can_be_a_folder) {
        std::optional<open_folder> folder;
        std::error_code why;
        if (can_be_a_folder) {
            try {
                folder.emplace(open());
            } catch (const std::system_error &error) {
                why = error.code();
            }
        }
        file_status found{};
        try {
            found = folder ? folder->status() : status();
        } catch (const std::system_error &error) {
            return failed(path, error.code());
        }
        const bool goes_on = entry(path, found, target);
        if (found.type != "folder" || !goes_on)
            return;
        if (folder) {
            if (steps.size() >= most_open_folders)
                (steps.end() - most_open_folders)->folder.close_for_now();
            steps.push_back({std::move(path), std::move(*folder)});
            return;
        }
        failed(path, may_be_no_folder(why) ? std::make_error_code(std::errc::no_such_file_or_directory) : why);
        end_of_a_folder(path);
    };
    enter(
        root, [&] { return open_folder{root}; }, [&] { return status_of(root); },
        [&] { return std::filesystem::read_symlink(root); }, true);
    while (!steps.empty()) {
        step &here = steps.back();
        std::optional<open_folder::entry> next;
        try {
            next = here.folder.next();
        } catch (const std::system_error &error) {
            failed(here.path, error.code());
        }
        if (!next) {
            end_of_a_folder(here.path);
            if (steps.size() > 1)
                (steps.end() - 2)->folder.open_again_above(here.folder);
            steps.pop_back();
            continue;
        }
        const open_folder &above = here.folder;
        const std::string &name = next->name;
        enter(
            here.path / name, [&] { return open_folder{above, name}; }, [&] { return above.status_of(name); },
            [&] { return above.target_of(name); }, next->is_a_folder || !next->has_a_known_type);
    }
}

} // namespace typed

#endif
