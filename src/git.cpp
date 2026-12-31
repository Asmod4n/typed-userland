// git log and git status: one record for each commit and for each file that is not as in the last commit. git
// itself writes them in its formats for programs, with a zero byte at the end of each field. Everything else
// is the work of git alone.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// The order of the fields that the format asks for.
enum class field : std::uint8_t {
    commit,
    tree,
    parents,
    author,
    author_email,
    authored,
    committer,
    committer_email,
    committed,
    refs,
    subject,
    body
};
constexpr std::size_t count_of_fields = std::to_underlying(field::body) + 1;
constexpr std::string_view format_of_a_commit =
    "--format=tformat:%H%x00%T%x00%P%x00%an%x00%ae%x00%at%x00%cn%x00%ce%x00%ct%x00%D%x00%s%x00%b";

std::vector<std::string_view> parts_of(std::string_view text, std::string_view between)
{
    std::vector<std::string_view> parts;
    if (!text.empty())
        for (const auto part : text | std::views::split(between))
            parts.emplace_back(part);
    return parts;
}

std::optional<time_point> time_in(std::string_view seconds)
{
    const std::optional<std::int64_t> count = number_from<std::int64_t>(seconds);
    return count ? time_of(std::chrono::sys_seconds{std::chrono::seconds{*count}}) : std::nullopt;
}

void list_the_commits(const arguments &before, const arguments &given, record_writer &output)
{
    arguments asked = before;
    // The settings of a user can add a signature and colours, or change the character set.
    asked.append_range(arguments{"log", "-z", format_of_a_commit, "--no-show-signature", "--no-patch",
                                 "--no-color", "--encoding=UTF-8",
                                 // log.excludeDecoration of the user would take names away.
                                 "--decorate-refs=HEAD", "--decorate-refs=refs/heads/*", "--decorate-refs=refs/tags/*",
                                 "--decorate-refs=refs/remotes/*", "--decorate-refs=refs/stash"});
    asked.append_range(given);
    running_original git{"git", asked};
    std::array<std::string, count_of_fields> fields;
    const auto text_at = [&fields](field which) -> const std::string & {
        return fields.at(std::to_underlying(which));
    };
    while (std::getline(git.output(), fields.front(), '\0')) {
        for (std::string &each : fields | std::views::drop(1))
            if (!std::getline(git.output(), each, '\0'))
                throw std::runtime_error{"git ended inside a commit"};
        const std::vector<std::string> refs(
            std::from_range, parts_of(text_at(field::refs), ", ") |
                                 std::views::transform([](auto each) { return std::string{each}; }));
        output.write_record(records::commit{
            .commit = text_at(field::commit),
            .tree = text_at(field::tree),
            .parents = parts_of(text_at(field::parents), " "),
            .author = text_in_utf_8(text_at(field::author)),
            .author_email = text_in_utf_8(text_at(field::author_email)),
            .authored = fixed(time_in(text_at(field::authored))),
            .committer = text_in_utf_8(text_at(field::committer)),
            .committer_email = text_in_utf_8(text_at(field::committer_email)),
            .committed = fixed(time_in(text_at(field::committed))),
            .refs = {std::from_range, refs | std::views::transform(text_in_utf_8)},
            .subject = text_in_utf_8(text_at(field::subject)),
            .body = text_in_utf_8(text_at(field::body)),
        });
    }
    git.finish();
}

change_of_a_file word_for(char letter)
{
    using enum change_of_a_file;
    switch (letter) {
    case '.':
        return unchanged;
    case 'M':
        return modified;
    case 'T':
        return type_changed;
    case 'A':
        return added;
    case 'D':
        return deleted;
    case 'R':
        return renamed;
    case 'C':
        return copied;
    case 'U':
        return unmerged;
    default:
        return unknown;
    }
}

/// How many words stand before the path in each kind of line (git-status(1), "Porcelain Format Version 2").
std::size_t words_before_the_path(char kind)
{
    constexpr std::size_t of_a_changed_file = 8;
    constexpr std::size_t of_a_renamed_file = 9;
    constexpr std::size_t of_an_unmerged_file = 10;
    switch (kind) {
    case '1':
        return of_a_changed_file;
    case '2':
        return of_a_renamed_file;
    case 'u':
        return of_an_unmerged_file;
    case '?':
    case '!':
        return 1;
    default:
        throw std::runtime_error{"git gave a line that is no state of a file"};
    }
}

void list_the_changes(const arguments &before, const arguments &given, record_writer &output)
{
    arguments asked = before;
    // Without these, the settings of the user hide files, start a program, or add lines of another kind. And git
    // would write its index anew, which stops a commit that runs at the same time.
    asked.append_range(arguments{"--no-optional-locks", "-c", "core.fsmonitor=false", "status", "--porcelain=v2", "-z",
                                 "--no-show-stash", "--ignore-submodules=none", "--find-renames",
                                 "--untracked-files=normal"});
    asked.append_range(given);
    running_original git{"git", asked};
    for (std::string line; std::getline(git.output(), line, '\0');) {
        const char kind = line.empty() ? '\0' : line.front();
        std::size_t start = 0;
        for (std::size_t left = words_before_the_path(kind); left != 0; --left) {
            const std::size_t space = line.find(' ', start);
            if (space == std::string::npos)
                throw std::runtime_error{"git gave a line with no path"};
            start = space + 1;
        }
        records::change made{
            .path = bytes_of(line).subspan(start), .original_path = {}, .staged = {}, .unstaged = {}};
        std::string original_path;
        if (kind == '?' || kind == '!') {
            made.staged = change_of_a_file::unchanged;
            made.unstaged = kind == '?' ? change_of_a_file::untracked : change_of_a_file::ignored;
        } else if (kind == 'u') {
            // The letters say what each side of the merge did: `AA` is no file that somebody added.
            made.staged = change_of_a_file::unmerged;
            made.unstaged = change_of_a_file::unmerged;
        } else {
            made.staged = word_for(line.at(2));
            made.unstaged = word_for(line.at(3));
        }
        if (kind == '2') {
            if (!std::getline(git.output(), original_path, '\0'))
                throw std::runtime_error{"git ended inside a file"};
            made.original_path = bytes_of(original_path);
        }
        output.write_record(made);
    }
    git.finish();
}

/// The options that choose commits. The others, such as --oneline and -p, choose a text.
bool chooses_commits(std::string_view option)
{
    constexpr std::array<std::string_view, 11> whole{
        "--",         "-n",     "--all",     "--reverse",      "--merges", "--no-merges",
        "--branches", "--tags", "--remotes", "--first-parent", "--follow"};
    constexpr std::array<std::string_view, 9> with_a_value{
        "--since=",     "--until=", "--after=",     "--before=", "--author=",
        "--committer=", "--grep=",  "--max-count=", "--skip="};
    if (!option.starts_with('-') || std::ranges::contains(whole, option))
        return true;
    if (std::ranges::any_of(with_a_value,
                            [option](std::string_view each) { return option.starts_with(each); }))
        return true;
    option.remove_prefix(option.starts_with("-n") ? 2 : 1);
    return number_from<std::uint64_t>(option).has_value();
}

bool chooses_files(std::string_view option)
{
    return !option.starts_with('-') || option == "--" || option == "--ignored" || option.starts_with("-u") ||
           option.starts_with("--untracked-files=");
}

} // namespace

int typed::tools::git(const call &from)
{
    // `-C folder` may stand before the command.
    const std::span<const std::string_view> all{from.given};
    std::size_t start = 0;
    while (all.size() > start + 1 && all.subspan(start).front() == "-C")
        start += 2;
    const arguments before(std::from_range, all.first(start));
    const std::string_view command = start < all.size() ? all.subspan(start).front() : std::string_view{};
    const arguments given(std::from_range, all | std::views::drop(start + 1));
    // Behind `--` every word is a path.
    const auto options = given | std::views::take_while([](std::string_view each) { return each != "--"; });

    if (command == "log" && std::ranges::all_of(options, chooses_commits))
        return run(role::source_with_options, from, [&](const arguments &, record_writer &output) {
            list_the_commits(before, given, output);
        });
    if (command == "status" && std::ranges::all_of(options, chooses_files))
        return run(role::source_with_options, from, [&](const arguments &, record_writer &output) {
            list_the_changes(before, given, output);
        });
    return run(role::original, from, [](const arguments &, record_writer &) {});
}
