// uptime: how long the system runs, and its load (proc_uptime(5) and proc_loadavg(5)).
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void ask_for_the_load(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const std::string up = text_in("/proc/uptime").value_or("");
    const std::string load = text_in("/proc/loadavg").value_or("");
    const auto number_at = [](std::string_view text, std::size_t place) {
        const std::vector<std::string_view> words = words_of(text);
        const std::optional<double> number =
            place < words.size() ? number_from<double>(words.at(place)) : std::nullopt;
        if (!number)
            throw std::runtime_error{"/proc gives no load of the system"};
        return *number;
    };
    output.write_record(records::load{.up_seconds = number_at(up, 0),
                                      .load_1_minute = number_at(load, 0),
                                      .load_5_minutes = number_at(load, 1),
                                      .load_15_minutes = number_at(load, 2),
                                      .logins = fixed(every_login().transform([](const std::vector<login> &all) { return std::uint64_t{all.size()}; }))});
}

} // namespace

int typed::tools::uptime(const call &from)
{
    return run(role::source, from, ask_for_the_load);
}
