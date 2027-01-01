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
    asked.append_range(names_of_files(given));
    running_original original{tool, asked};
    for (std::string line; std::getline(original.output(), line, '\0');) {
        const std::string_view digits = std::string_view{line}.substr(0, line.find(' '));
        const std::optional<owned_value> digest = value_from_edn(std::format("h'{}'", digits));
        const auto *const held = digest ? std::get_if<bytes>(&digest->held) : nullptr;
        const std::optional<algorithm_of_a_digest> algorithm =
            word_from<algorithm_of_a_digest>(tool.substr(0, tool.rfind("sum")));
        if (held == nullptr || !algorithm || line.size() < digits.size() + before_the_name)
            throw std::runtime_error{std::format("{} gave a line that is no digest", tool)};
        output.write_record(records::digest{.path = bytes_of(line).subspan(digits.size() + before_the_name),
                                            .algorithm = *algorithm,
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
