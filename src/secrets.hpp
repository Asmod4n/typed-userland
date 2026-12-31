// The secrets in the arguments and in the environment of a program. The key says that its value is a secret,
// and the whole value is hidden: nothing looks into it. A list says which key it is. For a key that no list
// has, the name of the key decides. A URL is shown as it is: whoever writes a password into it does so on
// purpose.
#ifndef TYPED_SECRETS_HPP
#define TYPED_SECRETS_HPP

#include "records.hpp"

#include <cstddef>
#include <cstdint>
#include <istream>
#include <map>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <variant>
#include <vector>

namespace typed
{

/// The option that gives the secrets out.
inline constexpr std::string_view option_for_secrets = "--secrets";

struct part {
    std::string text;
    bool is_secret;
};
using parts = std::vector<part>;

/// What the list has for one program.
struct rules_of_a_program {
    std::string program;
    std::map<std::string, std::string> arguments;
    std::optional<std::vector<std::string>> attached;
    std::optional<std::map<std::string, std::string>> environment;
};

class secret_finder
{
  public:
    /// Reads the list, a sequence of rules. A list that it does not understand is an error.
    explicit secret_finder(std::istream &list);

    [[nodiscard]] std::vector<parts> arguments(std::span<const std::string_view> given) const;
    [[nodiscard]] parts variable(std::string_view name, std::string_view held) const;

  private:
    [[nodiscard]] const rules_of_a_program *rules_for(std::string_view word) const;
    [[nodiscard]] bool a_word_holds_a_secret(std::string_view text) const;

    std::vector<rules_of_a_program> programs_;
    std::map<std::string, std::string> variables_;
};

/// The finder with the list that belongs to this program.
[[nodiscard]] secret_finder finder_with_the_list_of_this_system();

/// With `shows_secrets`, the value stands in the tag. Without it, no byte of a secret comes through here.
[[nodiscard]] guarded_text guarded(const parts &all, bool shows_secrets);

} // namespace typed

#endif
