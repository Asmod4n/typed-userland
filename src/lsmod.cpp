// lsmod: every module of the kernel, from /proc/modules.
#include "proc.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// The place of each value in a line. Behind them stands the address, which only root sees.
enum class place : std::uint8_t { name = 0, size = 1, uses = 2, used_by = 3, state = 4 };

state_of_a_module word_for(std::string_view state)
{
    if (state == "Live")
        return state_of_a_module::live;
    if (state == "Loading")
        return state_of_a_module::loading;
    return state == "Unloading" ? state_of_a_module::unloading : state_of_a_module::unknown;
}

void list_the_modules(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    // A kernel that cannot load modules has no such file, and so it has no module.
    const std::string text = text_in(SYSTEM_ROOT "/proc/modules").value_or("");
    for (const auto part : text | std::views::split('\n')) {
        const std::vector<std::string_view> words = words_of(std::string_view{part});
        if (words.empty())
            continue;
        const auto word_at = [&words](place at) { return words.at(std::to_underlying(at)); };
        const auto count_at = [&word_at](place at) {
            return number_from<std::uint64_t>(word_at(at)).value_or(0);
        };
        std::vector<std::string_view> used_by;
        // `-` stands for none, and a comma stands behind each name. `[permanent]` is no name.
        for (const auto each : word_at(place::used_by) | std::views::split(','))
            if (const std::string_view name{each}; !name.empty() && name != "-" && !name.starts_with('['))
                used_by.push_back(name);
        output.write_record(records::kernel_module{.name = word_at(place::name),
                                                   .size = count_at(place::size),
                                                   .uses = count_at(place::uses),
                                                   .used_by = std::move(used_by),
                                                   .state = word_for(word_at(place::state))});
    }
}

} // namespace

int typed::tools::lsmod(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, list_the_modules);
}
