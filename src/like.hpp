// The comparison `like`: a pattern of SQL for a text and a byte string, and a network for an address.
#ifndef TYPED_LIKE_HPP
#define TYPED_LIKE_HPP

#include "records.hpp"

#include <simdutf.h>

namespace typed
{

/// The characters of a text in UTF-8, or nothing where it is none.
[[nodiscard]] inline std::optional<std::u32string> characters_of(std::string_view text)
{
    // The length is right for a text that is valid only, so the check stands first.
    if (!simdutf::validate_utf8(text))
        return std::nullopt;
    std::u32string characters(simdutf::utf32_length_from_utf8(text), U'\0');
    characters.resize(simdutf::convert_utf8_to_utf32(text, std::span<char32_t>{characters}));
    return characters;
}

/// `%` is any number of units, `_` is one, and `\` takes the next one as it is. A unit is a character of a
/// text, or a byte. Upper and lower case differ, and `%` goes over the end of a line.
template <class Unit> class pattern_of_sql
{
  public:
    explicit pattern_of_sql(std::span<const Unit> pattern)
    {
        bool is_taken_as_it_is = false;
        for (const Unit each : pattern) {
            if (std::exchange(is_taken_as_it_is, false))
                pieces_.back().push_back(each);
            else if (each == unit_of('\\'))
                is_taken_as_it_is = true;
            else if (each == unit_of('%'))
                pieces_.emplace_back();
            else
                pieces_.back().push_back(each == unit_of('_') ? std::nullopt : std::optional{each});
        }
        if (is_taken_as_it_is)
            throw std::invalid_argument{"a pattern cannot end with one \\"};
    }

    [[nodiscard]] bool fits(std::span<const Unit> whole) const
    {
        const auto is_the_same = [](Unit unit, const std::optional<Unit> &wanted) {
            return !wanted || *wanted == unit;
        };
        if (pieces_.size() == 1)
            return std::ranges::equal(whole, pieces_.front(), is_the_same);
        if (!std::ranges::starts_with(whole, pieces_.front(), is_the_same))
            return false;
        std::ranges::subrange rest{std::ranges::next(whole.begin(), std::ranges::ssize(pieces_.front())),
                                   whole.end()};
        // The first place that fits is always good enough: it leaves the most for the pieces behind it.
        for (const piece &each : pieces_ | std::views::drop(1) | std::views::take(pieces_.size() - 2)) {
            // `%%` is the same as `%`.
            if (each.empty())
                continue;
            const auto found = std::ranges::search(rest, each, is_the_same);
            if (found.empty())
                return false;
            rest = {found.end(), rest.end()};
        }
        return std::ranges::ends_with(rest, pieces_.back(), is_the_same);
    }

  private:
    using piece = std::vector<std::optional<Unit>>;
    static constexpr Unit unit_of(char character) { return Unit{std::bit_cast<unsigned char>(character)}; }

    /// What stands between the `%`. There is always one.
    std::vector<piece> pieces_ = std::vector<piece>(1);
};

/// Says whether the address is in the network. A socket of version 6 that speaks version 4 has the address
/// `::ffff:192.0.2.1` for `192.0.2.1` (RFC 4291, section 2.5.5.2), so a network of version 4 has it too.
[[nodiscard]] constexpr bool has(const cbor::ip_network &network, const cbor::ip_address &one)
{
    constexpr std::size_t size_of_version_4 = 4;
    static constexpr cbor::ip_network stand_for_version_4 = [] {
        cbor::ip_network made;
        const cbor::decode_result read = cbor::from_chars("::ffff:0:0/96", made);
        return read ? made : throw std::logic_error{"no network"};
    }();
    if (network.address().is_v6() || !stand_for_version_4.contains(one))
        return network.contains(one);
    std::array<std::byte, size_of_version_4> last{};
    std::ranges::copy(one.octets().last<size_of_version_4>(), last.begin());
    return network.contains(cbor::ip_address{last});
}

/// The argument behind `like`, which is read once. The kind of each field says what it means.
class like_pattern
{
  public:
    explicit like_pattern(std::string_view argument)
        : argument_{argument}, for_bytes_{std::as_bytes(std::span{argument})},
          network_{whole_text_as<cbor::ip_network>(argument)}
    {
        if (const std::optional<std::u32string> characters = characters_of(argument))
            for_text_.emplace(std::span<const char32_t>{*characters});
    }

    [[nodiscard]] bool fits(const value &field) const
    {
        return std::visit(
            [this]<class T>(const T &held) -> bool {
                if constexpr (std::same_as<T, std::string_view>)
                    return fits_the_text(held, std::as_bytes(std::span{held}));
                else if constexpr (std::same_as<T, bytes>)
                    // Most byte strings are names, and `_` is one character of a name too.
                    return fits_the_text(
                        std::string(std::from_range, held | std::views::transform([](std::byte each) {
                                                         return std::to_integer<char>(each);
                                                     })),
                        held);
                else if constexpr (std::same_as<T, any_item>)
                    return fits_the_address(held);
                else
                    return throw_for_the_kind();
            },
            field);
    }

  private:
    [[noreturn]] static bool throw_for_the_kind()
    {
        throw std::invalid_argument{"like takes a field that is a text, a byte string or an address"};
    }
    [[nodiscard]] bool fits_the_text(std::string_view text, bytes same) const
    {
        const std::optional<std::u32string> characters = for_text_ ? characters_of(text) : std::nullopt;
        return characters ? for_text_->fits(*characters) : for_bytes_.fits(same);
    }
    [[nodiscard]] bool fits_the_address(const any_item &item) const
    {
        const std::optional<cbor::ip_address> one = read_as<cbor::ip_address>(item);
        if (!one)
            throw_for_the_kind();
        if (!network_)
            throw std::invalid_argument{std::format(
                "{:?} is no network such as 192.0.2.0/24, and the field is an address", argument_)};
        return has(*network_, *one);
    }

    std::string_view argument_;
    pattern_of_sql<std::byte> for_bytes_;
    std::optional<pattern_of_sql<char32_t>> for_text_;
    std::optional<cbor::ip_network> network_;
};

} // namespace typed

#endif
