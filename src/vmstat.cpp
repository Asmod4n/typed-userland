// vmstat: what the system has done since its start (proc_stat(5), proc_vmstat(5) and proc_meminfo(5)). It is
// one record; the difference of two of them is what happened in between.
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// The place of each kind of time in the line `cpu` of /proc/stat.
enum class place : std::uint8_t {
    user = 0,
    nice = 1,
    kernel = 2,
    idle = 3,
    waiting = 4,
    interrupt = 5,
    soft_interrupt = 6,
    stolen = 7,
};

void ask_for_the_activity(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const std::string stat = text_in("/proc/stat").value_or("");
    const std::string pages = text_in("/proc/vmstat").value_or("");
    const std::string memory = text_in("/proc/meminfo").value_or("");
    const auto known = [](std::optional<std::uint64_t> number, std::string_view name) {
        if (!number)
            throw std::runtime_error{std::format("/proc has no {}", name)};
        return *number;
    };
    const auto count_of = [&](std::string_view name) { return known(number_behind(stat, name), name); };
    const auto size_of = [&](std::string_view name) { return known(bytes_behind(memory, name), name); };
    const units_of_the_kernel units = ask_for_the_units_of_the_kernel();
    const auto bytes_of_pages = [&](std::string_view name) {
        return product_of(known(number_behind(pages, name), name),
                          static_cast<std::uint64_t>(units.bytes_in_a_page));
    };
    const std::vector<std::string_view> times = words_of(line_of(stat, "cpu ").value_or(""));
    const auto seconds_at = [&](place at) {
        const std::size_t which = std::to_underlying(at);
        const std::int64_t ticks = which < times.size() ? number_in(times.at(which)) : 0;
        return static_cast<double>(ticks) / static_cast<double>(units.ticks_in_a_second);
    };
    output.write_record(
        records::activity{.running = count_of("procs_running "),
                          .blocked = count_of("procs_blocked "),
                          .memory_free = size_of("MemFree:"),
                          .buffers = size_of("Buffers:"),
                          .cache = sum_of(size_of("Cached:"), size_of("SReclaimable:")),
                          .swap_used = difference_of(size_of("SwapTotal:"), size_of("SwapFree:")),
                          .swapped_in = bytes_of_pages("pswpin "),
                          .swapped_out = bytes_of_pages("pswpout "),
                          // These two count units of 1024 bytes, also where a page is larger.
                          .read_from_devices = known(bytes_behind(pages, "pgpgin "), "pgpgin"),
                          .written_to_devices = known(bytes_behind(pages, "pgpgout "), "pgpgout"),
                          .interrupts = count_of("intr "),
                          .context_switches = count_of("ctxt "),
                          .processes_started = count_of("processes "),
                          .user_seconds = seconds_at(place::user),
                          .nice_seconds = seconds_at(place::nice),
                          .kernel_seconds = seconds_at(place::kernel),
                          .idle_seconds = seconds_at(place::idle),
                          .seconds_waiting_for_devices = seconds_at(place::waiting),
                          .interrupt_seconds = seconds_at(place::interrupt),
                          .soft_interrupt_seconds = seconds_at(place::soft_interrupt),
                          .stolen_seconds = seconds_at(place::stolen)});
}

} // namespace

int typed::tools::vmstat(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, ask_for_the_activity);
}
