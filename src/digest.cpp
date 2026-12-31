// sha256sum and its relatives: one record for each file. The original computes, and each of its lines is
// `digest  name` with a zero byte at the end.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void compute(std::string_view tool, const arguments &given, record_writer &output)
{
    // Behind the digest stand a space and a letter for the kind of the read.
    constexpr std::size_t before_the_name = 2;
    arguments asked{"--zero", "--"};
    asked.append_range(given);
    running_original original{tool, asked};
    for (std::string line; std::getline(original.output(), line, '\0');) {
        const std::string_view digits = std::string_view{line}.substr(0, line.find(' '));
        const std::optional<std::vector<char>> digest = item_from_edn(std::format("h'{}'", digits));
        const std::optional<bytes> held = digest ? read_as<bytes>(*digest) : std::nullopt;
        if (!held || line.size() < digits.size() + before_the_name)
            throw std::runtime_error{std::format("{} gave a line that is no digest", tool)};
        output.write_record(records::digest{.path = bytes_of(line).subspan(digits.size() + before_the_name),
                                            .algorithm = tool.substr(0, tool.rfind("sum")),
                                            .digest = *held});
    }
    original.finish();
}

} // namespace

int typed::tools::digest(const call &from)
{
    return run(role::source, from,
               [&from](const arguments &given, record_writer &output) { compute(from.name, given, output); });
}
