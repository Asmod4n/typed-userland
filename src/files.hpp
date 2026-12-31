// The record of a file, which ls, stat and find give, and the walk through a tree of folders.
#ifndef TYPED_FILES_HPP
#define TYPED_FILES_HPP

#include "tool.hpp"

#include <simdutf.h>

#include <cerrno>
#include <fstream>
#include <map>

namespace typed
{

[[nodiscard]] inline bytes bytes_of(const std::string &text)
{
    return std::as_bytes(std::span{text});
}

/// A text that nobody has checked for UTF-8. It points into the text that it was made of.
[[nodiscard]] inline text_or_bytes text_in_utf_8(std::string_view text)
{
    if (simdutf::validate_utf8(text))
        return text;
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
        write_fault({.error = why.message(), .tool = tool, .path = bytes_of(file.native())});
        ++count_;
    }
    void finish() const
    {
        if (count_ != 0)
            throw std::runtime_error{std::format("{} could not be read", count_)};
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
            const file_status status = status_of(file);
            const std::filesystem::path target =
                status.type == "link" ? std::filesystem::read_symlink(file) : std::filesystem::path{};
            const std::filesystem::path name = file.has_filename() ? file.filename() : file;
            output_.write_record(records::file{
                .path = bytes_of(file.native()),
                .name = bytes_of(name.native()),
                .type = status.type,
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
                .modified = status.modified,
                .accessed = status.accessed,
                .changed = status.changed,
                .created = status.created,
                .target = target.empty() ? std::nullopt : std::optional<bytes>{bytes_of(target.native())},
            });
        } catch (const std::system_error &error) {
            // A file can end between the list and this question.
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

/// Calls `entry` for the root and for each file below it, and `end_of_a_folder` behind the last file of each
/// folder. It follows no link. `failed` gets each folder that cannot be read.
template <class Entry, class End, class Failed>
void walk(const std::filesystem::path &root, const Entry &entry, const End &end_of_a_folder,
          const Failed &failed)
{
    struct open_folder {
        std::filesystem::path path;
        std::filesystem::directory_iterator next;
    };
    std::vector<open_folder> open;
    const auto enter = [&](const std::filesystem::path &file, std::filesystem::file_type type) {
        entry(file);
        if (type != std::filesystem::file_type::directory)
            return;
        std::error_code why;
        std::filesystem::directory_iterator first{file, why};
        if (why)
            failed(file, why);
        open.push_back({file, why ? std::filesystem::directory_iterator{} : std::move(first)});
    };
    enter(root, std::filesystem::symlink_status(root).type());
    while (!open.empty()) {
        open_folder &folder = open.back();
        if (folder.next == std::filesystem::directory_iterator{}) {
            end_of_a_folder(folder.path);
            open.pop_back();
            continue;
        }
        const std::filesystem::directory_entry found = *folder.next;
        std::error_code why;
        folder.next.increment(why);
        if (why)
            failed(folder.path, why);
        const std::filesystem::file_type type = found.symlink_status(why).type();
        enter(found.path(), type);
    }
}

} // namespace typed

#endif
