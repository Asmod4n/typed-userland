#include "record.hpp"

#include "foreign.hpp"
#include "formats.hpp"

#include <cbor/doc_end.hpp>

namespace typed
{

std::optional<owned_value> value_from_edn(std::string_view text)
{
    std::vector<char> message;
    const cbor::decode_result read = cbor::parse_edn(message, text);
    if (!read)
        return std::nullopt;
    const cbor::decode_result end = cbor::doc_end(message);
    if (!end || end.offset != message.size())
        return std::nullopt;
    return foreign::value_in(std::move(message));
}

std::strong_ordering order_of(const value &left, const value &right)
{
    return std::visit(
        []<class L, class R>(const L &x, const R &y) -> std::strong_ordering {
            if constexpr (whole_number<L> && whole_number<R>) {
                if (std::cmp_equal(x, y))
                    return std::strong_ordering::equal;
                return std::cmp_less(x, y) ? std::strong_ordering::less : std::strong_ordering::greater;
            } else if constexpr (with_no_order<L> || with_no_order<R>) {
                throw std::invalid_argument{
                    "only a number, a text, a byte string, a time and a bool have an order"};
            } else if constexpr (std::same_as<L, std::nullptr_t> || !std::same_as<L, R>) {
                throw std::invalid_argument{"two values of different types have no order"};
            } else if constexpr (std::same_as<L, bytes>) {
                return std::lexicographical_compare_three_way(x.begin(), x.end(), y.begin(), y.end());
            } else {
                return std::strong_order(x, y);
            }
        },
        left, right);
}

bool are_equal(const value &left, const value &right)
{
    return std::visit(
        []<class L, class R>(const L &x, const R &y) -> bool {
            if constexpr (whole_number<L> && whole_number<R>)
                return std::cmp_equal(x, y);
            else if constexpr (!std::same_as<L, R>)
                return false;
            else if constexpr (std::same_as<L, bytes>)
                return std::ranges::equal(x, y);
            else if constexpr (std::same_as<L, double>)
                return std::strong_order(x, y) == 0;
            else if constexpr (std::same_as<L, secret_view>)
                return x.content.has_value() == y.content.has_value() &&
                       std::ranges::equal(x.content.value_or(bytes{}), y.content.value_or(bytes{}));
            else if constexpr (std::same_as<L, other_item>)
                return x.kind == y.kind && (x.item == y.item || foreign::have_one_meaning(x.item, y.item));
            else
                return x == y;
        },
        left, right);
}

value literal_for(const value &field, std::string_view text, owned_value &memory)
{
    const std::optional<value> read = std::visit(
        [text]<class T>(const T &) -> std::optional<value> {
            if constexpr (whole_number<T>) {
                if (const auto positive = number_from<std::uint64_t>(text))
                    return *positive;
                return number_from<std::int64_t>(text);
            } else if constexpr (std::same_as<T, double>) {
                return number_from<double>(text);
            } else if constexpr (std::same_as<T, bool>) {
                if (text == "true" || text == "false")
                    return text == "true";
                return std::nullopt;
            } else if constexpr (std::same_as<T, std::string_view>) {
                return text;
            } else if constexpr (std::same_as<T, bytes>) {
                return std::as_bytes(std::span{text});
            } else if constexpr (std::same_as<T, time_point>) {
                return time_from(text);
            } else if constexpr (std::same_as<T, cbor::ip_address>) {
                return whole_text_as<cbor::ip_address>(text);
            } else {
                return std::nullopt;
            }
        },
        field);
    if (read)
        return *read;
    if (std::optional<owned_value> named = value_from_edn(text)) {
        memory = std::move(*named);
        const bool every_kind_can_stand_here =
            std::visit([]<class T>(const T &) { return with_no_order<T>; }, field);
        if (memory.held.index() == field.index() || every_kind_can_stand_here)
            return memory.held;
    }
    throw std::invalid_argument{std::format("{:?} is no value of the type of the field", text)};
}

} // namespace typed
