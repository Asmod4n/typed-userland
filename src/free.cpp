// free: the memory in bytes, with the same sums as free of procps (proc_meminfo(5)).
#include "amounts.hpp"
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void ask_for_the_memory(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const std::optional<std::string> text = text_in("/proc/meminfo");
    if (!text)
        throw std::runtime_error{"/proc/meminfo cannot be read"};
    const auto size_of = [&text](std::string_view name) {
        const std::optional<std::uint64_t> size = bytes_behind(*text, name);
        if (!size)
            throw std::runtime_error{std::format("/proc/meminfo has no {}", name)};
        return *size;
    };
    const std::uint64_t total = size_of("MemTotal:");
    const std::uint64_t available = size_of("MemAvailable:");
    const std::uint64_t swap_total = size_of("SwapTotal:");
    const std::uint64_t swap_free = size_of("SwapFree:");
    output.write_record(records::memory{.total = total,
                                        .used = difference_of(total, available),
                                        .free = size_of("MemFree:"),
                                        .shared = size_of("Shmem:"),
                                        .buffers = size_of("Buffers:"),
                                        .cache = sum_of(size_of("Cached:"), size_of("SReclaimable:")),
                                        .available = available,
                                        .swap_total = swap_total,
                                        .swap_used = difference_of(swap_total, swap_free),
                                        .swap_free = swap_free});
}

} // namespace

int typed::tools::free(const call &from)
{
    return run(role::source, from, ask_for_the_memory);
}
