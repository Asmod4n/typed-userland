// df: every mount with its sizes in bytes. A mount that gives no sizes, or that may not be asked, has none.
#include "amounts.hpp"
#include "files.hpp"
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

void list_the_mounts(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    for (const mount &each : every_mount()) {
        records::mount made{};
        made.source = bytes_of(each.source);
        made.target = bytes_of(each.target);
        made.type = each.type;
        if (const std::optional<room> space = room_of(each.target)) {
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
}

} // namespace

int typed::tools::df(const call &from)
{
    return run(role::source, from, list_the_mounts);
}
