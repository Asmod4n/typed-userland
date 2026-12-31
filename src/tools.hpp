// Every tool of the one program.
#ifndef TYPED_TOOLS_HPP
#define TYPED_TOOLS_HPP

#include "tool.hpp"

namespace typed::tools
{

[[nodiscard]] int cut(const call &from);
[[nodiscard]] int df(const call &from);
[[nodiscard]] int du(const call &from);
[[nodiscard]] int env(const call &from);
[[nodiscard]] int find(const call &from);
[[nodiscard]] int head(const call &from);
[[nodiscard]] int id(const call &from);
[[nodiscard]] int ls(const call &from);
[[nodiscard]] int printenv(const call &from);
[[nodiscard]] int ps(const call &from);
[[nodiscard]] int show(const call &from);
[[nodiscard]] int shuf(const call &from);
[[nodiscard]] int sort(const call &from);
[[nodiscard]] int stat(const call &from);
[[nodiscard]] int tac(const call &from);
[[nodiscard]] int tail(const call &from);
[[nodiscard]] int tuql(const call &from);
[[nodiscard]] int uname(const call &from);
[[nodiscard]] int uniq(const call &from);
[[nodiscard]] int values(const call &from);
[[nodiscard]] int wc(const call &from);
[[nodiscard]] int where(const call &from);
[[nodiscard]] int who(const call &from);
[[nodiscard]] int date(const call &from);
[[nodiscard]] int digest(const call &from);
[[nodiscard]] int free(const call &from);
[[nodiscard]] int from_json(const call &from);
[[nodiscard]] int git(const call &from);
[[nodiscard]] int ss(const call &from);
[[nodiscard]] int top(const call &from);
[[nodiscard]] int lsmod(const call &from);
[[nodiscard]] int lsof(const call &from);
[[nodiscard]] int lspci(const call &from);
[[nodiscard]] int lsusb(const call &from);
[[nodiscard]] int vmstat(const call &from);
[[nodiscard]] int uptime(const call &from);

} // namespace typed::tools

#endif
