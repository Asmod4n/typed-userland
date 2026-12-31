// The comparison `like`: a pattern of SQL for a text and a byte string, and a network for an address.
#ifndef TYPED_LIKE_HPP
#define TYPED_LIKE_HPP

#include "records.hpp"

#include <simdutf.h>

#include <tuple>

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

/// The addresses that have the same first bits (RFC 4632 and RFC 4291). An address of version 4 is held as
/// the one of version 6 that stands for it, `::ffff:192.0.2.1` (RFC 4291, section 2.5.5.2). So a network of
/// version 4 has the address of a socket of version 6 that speaks version 4.
class network
{
  public:
    /// Nothing where the text is no network such as `192.0.2.0/24` and no address.
    [[nodiscard]] static std::optional<network> from(std::string_view text)
    {
        const std::optional<std::vector<char>> item = item_from_edn(std::format("IP'{}'", text));
        if (!item)
            return std::nullopt;
        if (const auto one = read_as<address>(*item))
            return network{
                std::visit([](const auto &held) { return bytes_of_the_address(held.content); }, *one),
                bits_of_an_address, std::holds_alternative<address_4>(*one)};
        if (const auto some = read_as<network_4>(*item))
            return network{bytes_of_the_address_4(std::get<1>(some->content)),
                           bits_before_version_4 + std::get<0>(some->content), true};
        if (const auto some = read_as<network_6>(*item))
            return network{bytes_of_the_address(std::get<1>(some->content)), std::get<0>(some->content),
                           false};
        return std::nullopt;
    }

    [[nodiscard]] bool has(const address &one) const;

  private:
    using all_bytes = std::array<std::byte, bytes_of_version_6>;
    /// The length stands first, and the zeros at the end of the bytes are left out (RFC 9164, section 3.2).
    using parts = std::tuple<std::uint8_t, std::vector<std::byte>>;
    using network_4 = cbor::tagged_item<parts, tag_of_version_4>;
    using network_6 = cbor::tagged_item<parts, tag_of_version_6>;
    static constexpr std::size_t bits_of_an_address = 128;
    static constexpr std::size_t bits_before_version_4 = 96;

    network(const all_bytes &of, std::size_t count_of_bits, bool is_of_version_4)
        : bytes_{of}, count_of_bits_{count_of_bits}, is_of_version_4_{is_of_version_4}
    {
    }

    /// Copies what is there. zip ends with the shorter one, so no byte lands outside.
    static all_bytes bytes_of_the_address(bytes held)
    {
        all_bytes made{};
        for (auto [to, from] : std::views::zip(made, held))
            to = from;
        return made;
    }
    static all_bytes bytes_of_the_address_4(bytes held)
    {
        constexpr std::size_t zeros = 10;
        constexpr std::byte set{0xff};
        all_bytes made{};
        std::ranges::fill(made | std::views::drop(zeros) | std::views::take(2), set);
        for (auto [to, from] : std::views::zip(made | std::views::drop(zeros + 2), held))
            to = from;
        return made;
    }
    static all_bytes bytes_of_the_address(const std::array<std::byte, 4> &held)
    {
        return bytes_of_the_address_4(bytes{held});
    }

    static auto bits_of(const all_bytes &of)
    {
        static constexpr std::array each_bit{std::byte{0x80}, std::byte{0x40}, std::byte{0x20},
                                             std::byte{0x10}, std::byte{0x08}, std::byte{0x04},
                                             std::byte{0x02}, std::byte{0x01}};
        return std::views::cartesian_product(of, each_bit) | std::views::transform([](const auto &pair) {
                   return (std::get<0>(pair) & std::get<1>(pair)) != std::byte{};
               });
    }

    all_bytes bytes_;
    std::size_t count_of_bits_;
    bool is_of_version_4_;
};

inline bool network::has(const address &one) const
{
    if (!is_of_version_4_ && std::holds_alternative<address_4>(one))
        return false;
    const all_bytes other =
        std::visit([](const auto &held) { return bytes_of_the_address(held.content); }, one);
    return std::ranges::equal(bits_of(bytes_) | std::views::take(count_of_bits_),
                              bits_of(other) | std::views::take(count_of_bits_));
}

/// The argument behind `like`, which is read once. The kind of each field says what it means.
class like_pattern
{
  public:
    explicit like_pattern(std::string_view argument)
        : argument_{argument}, for_bytes_{std::as_bytes(std::span{argument})},
          network_{network::from(argument)}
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
        const std::optional<address> one = read_as<address>(item);
        if (!one)
            throw_for_the_kind();
        if (!network_)
            throw std::invalid_argument{std::format(
                "{:?} is no network such as 192.0.2.0/24, and the field is an address", argument_)};
        return network_->has(*one);
    }

    std::string_view argument_;
    pattern_of_sql<std::byte> for_bytes_;
    std::optional<pattern_of_sql<char32_t>> for_text_;
    std::optional<network> network_;
};

} // namespace typed

#endif
