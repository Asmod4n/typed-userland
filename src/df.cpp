// df: every mount with its sizes in bytes, from /proc/self/mountinfo (proc_pid_mountinfo(5)). A mount that gives no
// sizes, that may not be asked, or that another mount covers, has none.
#include "amounts.hpp"
#include "files.hpp"
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// The part that is used, of all that a user can take, rounded up as df does. Nothing where there is no room.
std::optional<std::uint64_t> percent_of(std::uint64_t used, std::uint64_t available)
{
    constexpr std::uint64_t whole = 100;
    const std::uint64_t all = sum_of(used, available);
    if (all == 0)
        return std::nullopt;
    if (used > greatest / whole)
        return used / (all / whole);
    return used * whole / all + (used * whole % all != 0 ? 1U : 0U);
}

struct mount {
    std::uint64_t id;
    std::uint64_t device;
    std::string source;
    std::string target;
    std::string type;
};

/// The kernel writes a blank, the end of a line and a backslash of a name as `\040`.
std::string without_escapes(std::string_view field)
{
    constexpr std::size_t digits = 3;
    constexpr int octal = 8;
    std::string made;
    for (std::size_t place = field.find('\\'); place != std::string_view::npos; place = field.find('\\')) {
        made += field.substr(0, place);
        field.remove_prefix(place + 1);
        const std::string_view number = field.substr(0, digits);
        const std::optional<std::uint8_t> byte = number_from<std::uint8_t>(number, octal);
        if (!byte || number.size() != digits)
            throw std::runtime_error{"/proc/self/mountinfo has an unknown escape"};
        made.push_back(std::bit_cast<char>(*byte));
        field.remove_prefix(digits);
    }
    return made.append(field);
}

mount mount_from(std::string_view line)
{
    enum class place : std::uint8_t { id, parent, device, root, target, options };
    enum class place_behind_the_dash : std::uint8_t { type = 1, source };
    // A source can be empty, so two blanks stand for a field between them.
    std::vector<std::string_view> fields;
    for (const auto each : line | std::views::split(' '))
        fields.emplace_back(each);
    const auto field_at = [&fields](place at) { return fields.at(std::to_underlying(at)); };
    // The number of fields before the dash changes from mount to mount.
    const std::ranges::subrange behind{std::ranges::find(fields | std::views::drop(std::to_underlying(place::options)), "-"),
                                       fields.end()};
    const auto field_behind = [&behind](place_behind_the_dash at) -> std::string_view {
        const auto rest = behind | std::views::drop(std::to_underlying(at));
        if (rest.empty())
            throw std::runtime_error{"a line of /proc/self/mountinfo is too short"};
        return rest.front();
    };
    const std::optional<std::uint64_t> id = number_from<std::uint64_t>(field_at(place::id));
    const std::string_view device = field_at(place::device);
    const std::size_t colon = device.find(':');
    const auto major_number = number_from<std::uint32_t>(device.substr(0, colon));
    const auto minor_number = number_from<std::uint32_t>(device.substr(std::ranges::min(colon, device.size() - 1) + 1));
    if (!id || !major_number || !minor_number)
        throw std::runtime_error{"a line of /proc/self/mountinfo has no numbers"};
    return {.id = *id,
            .device = number_of_the_device(*major_number, *minor_number),
            .source = without_escapes(field_behind(place_behind_the_dash::source)),
            .target = without_escapes(field_at(place::target)),
            .type = without_escapes(field_behind(place_behind_the_dash::type))};
}

std::vector<mount> every_mount()
{
    const std::optional<std::string> text = text_in("/proc/self/mountinfo");
    if (!text)
        throw std::runtime_error{"/proc/self/mountinfo cannot be read"};
    std::vector<mount> found;
    for (const auto each : *text | std::views::split('\n'))
        if (const std::string_view line{each}; !line.empty())
            found.push_back(mount_from(line));
    return found;
}

void list_the_mounts(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    unread_files unread;
    const std::vector<mount> mounts = every_mount();
    const std::vector<answer_of_a_mount> answers =
        answers_of({std::from_range, mounts | std::views::transform([](const mount &each) {
                                         return place_of_a_mount{each.target, each.id};
                                     })});
    for (const auto &[each, answer] : std::views::zip(mounts, answers)) {
        if (!answer.came_in_time)
            unread.add("df", each.target, "the file system does not answer");
        records::mount made{};
        made.source = bytes_of(each.source);
        made.target = bytes_of(each.target);
        made.type = each.type;
        made.device = each.device;
        made.covered = fixed(answer.covered);
        if (const std::optional<room> &space = answer.space) {
            const std::uint64_t used = difference_of(space->blocks, space->free_blocks);
            const std::uint64_t used_files = difference_of(space->files, space->free_files);
            made.size = {true, product_of(space->blocks, space->bytes_in_a_block)};
            made.used = {true, product_of(used, space->bytes_in_a_block)};
            made.available = {true, product_of(space->available_blocks, space->bytes_in_a_block)};
            made.used_percent = fixed(percent_of(used, space->available_blocks));
            made.inodes = {true, space->files};
            made.inodes_used = {true, used_files};
            made.inodes_available = {true, space->free_files};
            made.inodes_used_percent = fixed(percent_of(used_files, space->free_files));
        }
        output.write_record(made);
    }
    unread.finish();
}

} // namespace

int typed::tools::df(const call &from)
{
    return run(role::source, from, list_the_mounts);
}
