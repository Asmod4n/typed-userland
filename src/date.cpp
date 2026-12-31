// date: the time now, and the time zone of this system or of the variable TZ.
#include "tool.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// `CET-1CEST` or `<+03>-3`: a name with its offset (POSIX).
bool is_a_rule(std::string_view text)
{
    const std::size_t behind_the_name =
        text.starts_with('<') ? text.find('>') : text.find_first_of("+-0123456789,/");
    return behind_the_name != std::string_view::npos && behind_the_name >= 3 &&
           text.substr(behind_the_name).find_first_of("0123456789") != std::string_view::npos &&
           !text.contains('/');
}

/// The name of the zone. Nothing where TZ holds a rule or a file, and where /etc/localtime is a copy of a zone.
std::optional<std::string> name_of_the_zone()
{
    const char *const set = std::getenv("TZ");
    if (set == nullptr) {
        std::error_code is_no_link;
        const std::string target = std::filesystem::read_symlink("/etc/localtime", is_no_link).string();
        constexpr std::string_view folder = "zoneinfo/";
        const std::size_t start = target.rfind(folder);
        if (is_no_link || start == std::string::npos)
            return std::nullopt;
        return target.substr(start + folder.size());
    }
    std::string_view name{set};
    if (name.starts_with(':'))
        name.remove_prefix(1);
    if (name.empty())
        return "UTC";
    if (name.starts_with('/') || is_a_rule(name))
        return std::nullopt;
    try {
        return std::string{std::chrono::locate_zone(name)->name()};
    } catch (const std::runtime_error &) {
        // The library of C takes UTC for it and says nothing.
        throw std::invalid_argument{std::format("TZ holds {:?}, and this system knows no such zone", name)};
    }
}

void ask_for_the_time(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    records::time made{};
    made.time = std::chrono::system_clock::now();
    made.zone = name_of_the_zone();
    local_time here = local_time_at(std::chrono::floor<std::chrono::seconds>(made.time));
    made.abbreviation = std::move(here.abbreviation);
    made.offset_seconds = {true, here.offset.count()};
    output.write_record(made);
}

} // namespace

int typed::tools::date(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, ask_for_the_time);
}
