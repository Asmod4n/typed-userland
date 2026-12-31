#include "secrets.hpp"

#include "stream.hpp"

#include <algorithm>
#include <array>
#include <format>
#include <fstream>
#include <iterator>
#include <ranges>
#include <stdexcept>

namespace typed
{

namespace
{

constexpr std::string_view type_of_a_secret = "secret";
constexpr std::array<std::string_view, 4> known_types{type_of_a_secret, "number", "path", "text"};
constexpr std::string_view white_space = " \t\n\v\f\r";

/// The letters of ASCII in lower case, with no `-`, `_` and `.`.
std::string plain(std::string_view name)
{
    std::string made;
    for (const char each : name) {
        if (std::string_view{"-_."}.contains(each))
            continue;
        const bool is_upper = each >= 'A' && each <= 'Z';
        made.push_back(is_upper ? std::string_view{"abcdefghijklmnopqrstuvwxyz"}.at(
                                      std::string_view{"ABCDEFGHIJKLMNOPQRSTUVWXYZ"}.find(each))
                                : each);
    }
    return made;
}

/// Guesses from the name of a key. A name such as `--password-file` says where a secret is, and that is none.
bool sounds_like_a_secret(std::string_view key)
{
    constexpr std::array<std::string_view, 14> words{
        "password", "passwd",    "passphrase", "passwort",   "passcode",      "secret",    "token",
        "apikey",   "accesskey", "privatekey", "credential", "authorization", "signature", "pwd"};
    constexpr std::array<std::string_view, 7> ends_of_a_place{"file",  "path", "dir",   "fd",
                                                              "stdin", "sock", "socket"};
    const std::string name = plain(key);
    if (name == "pwd" || name == "oldpwd" ||
        std::ranges::any_of(ends_of_a_place, [&name](std::string_view end) { return name.ends_with(end); }))
        return false;
    return name == "sig" || name.ends_with("pass") ||
           std::ranges::any_of(words, [&name](std::string_view word) { return name.contains(word); });
}

/// What an argument says: its parts, and whether the next word is the secret that belongs to it.
struct reading {
    parts found;
    bool next_is_a_secret = false;
};

reading word_alone(std::string_view argument, bool next_is_a_secret)
{
    reading made;
    made.found.push_back({std::string{argument}, false});
    made.next_is_a_secret = next_is_a_secret;
    return made;
}

reading key_and_secret(std::string_view key, std::string_view held)
{
    reading made = word_alone(key, false);
    made.found.push_back({std::string{held}, true});
    return made;
}

bool is_attached(const rules_of_a_program &rules, const std::string &key)
{
    return rules.attached && std::ranges::contains(*rules.attached, key);
}

reading key_alone(const rules_of_a_program &rules, const std::string &key, std::string_view argument)
{
    return word_alone(argument, !is_attached(rules, key));
}

/// `-pWORD`, `-u WORD` and `-sSu WORD`: one dash and letters, of which the first with a value takes the rest.
std::optional<reading> reading_of_letters(const rules_of_a_program &rules, std::string_view argument)
{
    for (std::size_t place = 1; place < argument.size(); ++place) {
        const std::string key{'-', argument.at(place)};
        const auto known = rules.arguments.find(key);
        if (known == rules.arguments.end())
            continue;
        if (known->second != type_of_a_secret)
            return word_alone(argument, false);
        const std::string_view rest = argument.substr(place + 1);
        return rest.empty() ? key_alone(rules, key, argument)
                            : key_and_secret(argument.substr(0, place + 1), rest);
    }
    return std::nullopt;
}

/// The entry for a long name, which getopt lets a user shorten.
const std::pair<const std::string, std::string> *entry_for(const rules_of_a_program &rules,
                                                           std::string_view name)
{
    const auto known = rules.arguments.find(std::string{name});
    if (known != rules.arguments.end())
        return &*known;
    if (!name.starts_with("--") || name.size() < std::string_view{"--p"}.size())
        return nullptr;
    const auto longer = std::ranges::find_if(rules.arguments, [name](const auto &each) {
        return each.first.starts_with(name) && each.second == type_of_a_secret;
    });
    return longer == rules.arguments.end() ? nullptr : &*longer;
}

reading reading_of_an_option(const rules_of_a_program *rules, std::string_view argument)
{
    const std::size_t equals = argument.find('=');
    const std::string_view name = argument.substr(0, equals);
    const bool has_a_value = equals != std::string_view::npos;
    const auto read_as_a_secret = [&](const std::string &key) {
        if (has_a_value)
            return key_and_secret(argument.substr(0, equals + 1), argument.substr(equals + 1));
        return rules == nullptr ? word_alone(argument, true) : key_alone(*rules, key, argument);
    };
    if (rules != nullptr) {
        const bool is_long = name.size() > std::string_view{"-p"}.size();
        if (const auto *const entry = is_long ? entry_for(*rules, name) : nullptr)
            return entry->second == type_of_a_secret ? read_as_a_secret(entry->first)
                                                     : word_alone(argument, false);
        if (!argument.starts_with("--"))
            if (const std::optional<reading> letters = reading_of_letters(*rules, argument))
                return *letters;
    }
    return sounds_like_a_secret(name) ? read_as_a_secret(std::string{name}) : word_alone(argument, false);
}

bool holds_a_secret(const parts &all)
{
    return std::ranges::any_of(all, &part::is_secret);
}

void check_the_types(const std::string &program, const std::map<std::string, std::string> &types)
{
    for (const auto &[key, type] : types)
        if (!std::ranges::contains(known_types, type))
            throw std::runtime_error{std::format(
                "the list of the secrets has an unknown type {:?} for {} of {}", type, key, program)};
}

} // namespace

secret_finder::secret_finder(std::istream &list)
{
    item_reader input{list};
    while (const std::optional<std::span<const char>> item = input.next()) {
        rules_of_a_program rules;
        const cbor::decode_result read = cbor::structs::decode(*item, rules);
        if (!read)
            throw std::runtime_error{
                std::format("the list of the secrets holds no rules, see byte {} of an item: {}", read.offset,
                            make_error_code(read.ec).message())};
        check_the_types(rules.program, rules.arguments);
        if (rules.environment) {
            check_the_types(rules.program, *rules.environment);
            variables_.insert(rules.environment->begin(), rules.environment->end());
        }
        programs_.push_back(std::move(rules));
    }
}

const rules_of_a_program *secret_finder::rules_for(std::string_view word) const
{
    const std::string_view name = word.substr(word.find_last_of('/') + 1);
    const auto found = std::ranges::find(programs_, name, &rules_of_a_program::program);
    return found == programs_.end() ? nullptr : &*found;
}

/// A text with spaces can be a command for a shell, such as `sh -c "mysql -pWORD"`.
bool secret_finder::a_word_holds_a_secret(std::string_view text) const
{
    std::vector<std::string_view> words;
    for (std::size_t first = text.find_first_not_of(white_space); first != std::string_view::npos;
         first = text.find_first_not_of(white_space, first)) {
        const std::size_t end = std::ranges::min(text.find_first_of(white_space, first), text.size());
        words.push_back(text.substr(first, end - first));
        first = end;
    }
    return words.size() > 1 && std::ranges::any_of(arguments(words), holds_a_secret);
}

std::vector<parts> secret_finder::arguments(std::span<const std::string_view> given) const
{
    std::vector<parts> made;
    const rules_of_a_program *rules = nullptr;
    bool is_the_secret = false;
    for (const std::string_view argument : given) {
        if (std::exchange(is_the_secret, false)) {
            made.push_back({{std::string{argument}, true}});
            continue;
        }
        // A program can start another one: `sudo mysql -pWORD`.
        if (const rules_of_a_program *const named = rules_for(argument))
            rules = named;
        if (argument.find_first_of(white_space) != std::string_view::npos &&
            a_word_holds_a_secret(argument)) {
            made.push_back({{std::string{argument}, true}});
            continue;
        }
        if (argument.starts_with('-')) {
            reading read = reading_of_an_option(rules, argument);
            is_the_secret = read.next_is_a_secret;
            made.push_back(std::move(read.found));
            continue;
        }
        const std::size_t equals = argument.find('=');
        if (equals != std::string_view::npos && !argument.substr(0, equals).contains("://") &&
            holds_a_secret(variable(argument.substr(0, equals), argument.substr(equals + 1)))) {
            parts found{{std::string{argument.substr(0, equals + 1)}, false}};
            found.append_range(variable(argument.substr(0, equals), argument.substr(equals + 1)));
            made.push_back(std::move(found));
            continue;
        }
        made.push_back({{std::string{argument}, false}});
    }
    return made;
}

parts secret_finder::variable(std::string_view name, std::string_view held) const
{
    const auto known = variables_.find(std::string{name});
    const bool is_secret = known != variables_.end()
                               ? known->second == type_of_a_secret
                               : sounds_like_a_secret(name) || plain(name).ends_with("key");
    if (is_secret || a_word_holds_a_secret(held))
        return {{std::string{held}, true}};
    return {{std::string{held}, false}};
}

secret_finder finder_with_the_list_of_this_system()
{
    std::ifstream list{SECRETS_FILE, std::ios::binary};
    if (!list)
        throw std::runtime_error{"the list of the secrets is missing: " SECRETS_FILE};
    return secret_finder{list};
}

guarded_text guarded(const parts &all, bool shows_secrets)
{
    const auto fill = [shows_secrets](auto &made, const part &each) {
        const std::span<const std::byte> held = std::as_bytes(std::span{each.text});
        if (!each.is_secret) {
            made.template emplace<owned_bytes>(std::from_range, held);
            return;
        }
        secret &hidden = made.template emplace<secret>();
        if (shows_secrets)
            hidden.content.template emplace<owned_bytes>(std::from_range, held);
    };
    parts visible;
    std::ranges::copy_if(all, std::back_inserter(visible),
                         [](const part &each) { return each.is_secret || !each.text.empty(); });
    guarded_text made;
    if (visible.size() == 1) {
        fill(made, visible.front());
    } else if (!visible.empty()) {
        std::vector<piece> &pieces = made.emplace<std::vector<piece>>();
        for (const part &each : visible)
            fill(pieces.emplace_back(), each);
    }
    return made;
}

} // namespace typed
