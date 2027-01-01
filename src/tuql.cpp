// tuql statement: one select of SQL over the records of the typed tools. Each table is a tool,
// which this program starts itself: `from ps`, and `from run('git log -n 20')`. Without any quotes, each word
// is an argument: tuql SELECT name FROM ps WHERE user EQ root
// With no `from`, the records come out of the pipe: ps | tuql WHERE user EQ root ORDER BY resident
#include "sql.hpp"
#include "tool.hpp"
#include "tools.hpp"
#include "words.hpp"

namespace
{

using namespace typed;

void answer(const arguments &given, record_writer &output)
{
    if (given.empty())
        throw std::invalid_argument{
            "use: tuql SELECT name resident FROM ps WHERE user EQ root, or as one text of SQL: tuql "
            "\"select name, resident from ps where user = 'root'\""};
    const auto write = [&output](std::string_view shape, std::span<const value> made) {
        output.write_fields(0, shape, made);
    };
    if (given.size() == 1)
        return give_the_answer(std::string{given.front()}, {}, write);
    const sql_with_values made = sql_from_words(given, words::of_a_statement);
    give_the_answer(made.text, made.values, write);
}

} // namespace

int typed::tools::tuql(const call &from)
{
    return run(role::of_its_own, from, answer);
}
