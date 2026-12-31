// date: the time now, and the time zone of this system or of the variable TZ.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// Nothing where the system has no list of time zones, or where TZ holds a rule and no name of a zone.
const std::chrono::time_zone *zone_of_this_system()
{
    const char *const set = std::getenv("TZ");
    const std::string_view name = set == nullptr ? std::string_view{} : std::string_view{set};
    try {
        return name.empty() ? std::chrono::current_zone() : std::chrono::locate_zone(name);
    } catch (const std::runtime_error &) {
        return nullptr;
    }
}

void ask_for_the_time(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    records::time made{};
    made.time = std::chrono::system_clock::now();
    if (const std::chrono::time_zone *const zone = zone_of_this_system()) {
        const std::chrono::sys_info rule = zone->get_info(made.time);
        made.zone = zone->name();
        made.abbreviation = rule.abbrev;
        made.offset_seconds = {true, rule.offset.count()};
    }
    output.write_record(made);
}

} // namespace

int typed::tools::date(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, ask_for_the_time);
}
