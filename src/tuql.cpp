// tuql statement [value...]: one select of SQL over the records of the typed tools. Each table is a tool,
// which this program starts itself: `from ps`, and `from run('git log -n 20')`. Without any quotes, each word
// is an argument: tuql select name from ps where user = root
// With no `from`, the records come out of the pipe: ps | tuql where user = root order by resident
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
            "use: tuql select name, resident from ps where user = root, or as one text: tuql "
            "\"select name, resident from ps where user = ?\" root"};
    const auto write = [&output](std::string_view shape, std::span<const value> made) {
        output.write_fields(0, shape, made);
    };
    if (starts_with_a_select(given.front()) || starts_behind_the_select(given.front())) {
        const sql_of_words made = sql_from_words(given, words::of_a_statement);
        return give_the_answer(made.text, made.values, write);
    }
    give_the_answer(std::string{given.front()}, std::span{given}.subspan(1), write);
}

} // namespace

int typed::tools::tuql(const call &from)
{
    return run(role::of_its_own, from, answer);
}
