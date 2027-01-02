// The one place that calls SQLite. SQLite reads the condition and joins its parts. The values are compared
// here, by the kinds that CBOR has, because SQLite has only five.
//
// Nothing is stored in SQLite: its table `r` is the stream, and a row is the record that was read last. A
// name in the condition that SQLite does not know becomes a column, which is the field with this name.
#include "sql.hpp"

#include "foreign.hpp"
#include "like.hpp"
#include "platform.hpp"
#include "source.hpp"
#include "stream.hpp"
#include "table.hpp"
#include "words.hpp"

#include <sqlite3.h>

#include <bit>
#include <cmath>
#include <deque>
#include <exception>
#include <functional>
#include <iostream>
#include <limits>
#include <list>
#include <locale>
#include <map>
#include <memory>
#include <memory_resource>
#include <random>
#include <set>

namespace typed
{
namespace
{

/// The bytes that SQLite hands over. It counts them with an int that is never negative.
std::string_view text_at(const void *place, int size)
{
    if (place == nullptr)
        return {};
    const std::size_t count = std::bit_cast<unsigned>(size);
    return {std::start_lifetime_as_array<char>(place, count), count};
}

std::string_view text_of(sqlite3_value *held)
{
    // The size is right only after the value was made a text.
    const void *const place = sqlite3_value_blob(held);
    return text_at(place, sqlite3_value_bytes(held));
}

/// The kinds that stand in one order. A column has one of them in the whole input.
enum class family : std::uint8_t { text, number, logic, time, other };

family family_of(const value &held)
{
    return std::visit(
        []<class T>(const T &) {
            if constexpr (std::same_as<T, std::string_view> || std::same_as<T, bytes>)
                return family::text;
            else if constexpr (whole_number<T> || std::same_as<T, double>)
                return family::number;
            else if constexpr (std::same_as<T, bool>)
                return family::logic;
            else if constexpr (std::same_as<T, time_point>)
                return family::time;
            else
                return family::other;
        },
        held);
}

/// Two values without an order of their own, such as a list and an address, are not of one kind.
bool are_of_one_kind(const value &left, const value &right)
{
    if (family_of(left) != family_of(right))
        return false;
    const auto *const one = std::get_if<other_item>(&left);
    const auto *const other = std::get_if<other_item>(&right);
    if (one != nullptr && other != nullptr)
        return one->kind == other->kind;
    return family_of(left) != family::other || left.index() == right.index();
}

/// A value as SQLite sees it where it is no number.
std::string text_for_sqlite(const value &held)
{
    return std::visit(
        []<class T>(const T &one) -> std::string {
            if constexpr (std::same_as<T, std::string_view>)
                return std::string{one};
            else if constexpr (std::same_as<T, bytes>)
                return std::string(std::from_range, one | std::views::transform([](std::byte each) {
                                                        return std::to_integer<char>(each);
                                                    }));
            else if constexpr (std::same_as<T, bool>)
                // SQLite has no bool. Its `true` is 1.
                return one ? "1" : "0";
            else if constexpr (std::same_as<T, time_point>)
                return std::format("{:%FT%TZ}", one);
            else if constexpr (with_no_order<T>)
                return text_of_an_item(one);
            else if constexpr (std::same_as<T, std::nullptr_t>)
                return {};
            else
                return std::format("{}", one);
        },
        held);
}

/// What a secret holds, where it shows it. A hidden one, which is `TAG(null)`, and `undefined` say no value, and that
/// is NULL.
std::optional<owned_value> without_the_secret(std::optional<owned_value> found)
{
    if (!found)
        return found;
    if (const auto *const guarded = std::get_if<secret_view>(&found->held)) {
        if (!guarded->content)
            return std::nullopt;
        const bytes shown = *guarded->content;
        found->held = shown;
    }
    const auto *const other = std::get_if<other_item>(&found->held);
    if (other != nullptr && other->kind == other_kind::undefined)
        return std::nullopt;
    if (other != nullptr && other->kind == other_kind::secret)
        return without_the_secret(foreign::content_of(*other));
    return found;
}

/// The values that the condition writes in the diagnostic notation, such as `IP'192.0.2.5'`. SQLite sees a
/// word for each, and gives it back to a comparison, which finds the value here. No input can hold such a
/// word, because it has a number by chance in it.
class constants_in_edn
{
  public:
    /// The word for the value.
    const std::string &add(owned_value item)
    {
        constant &made = constants_.emplace_back();
        made.item = std::move(item);
        made.held = made.item.held;
        made.word = std::format("EDN {:08x}{:08x} {}", chance_(), chance_(), constants_.size());
        if (const auto *const text = std::get_if<std::string_view>(&made.held))
            made.characters = *text;
        else if (const auto *const some = std::get_if<bytes>(&made.held))
            made.characters.assign_range(
                *some | std::views::transform([](std::byte each) { return std::to_integer<char>(each); }));
        else if (const auto *const other = std::get_if<other_item>(&made.held);
                 other != nullptr && other->kind == other_kind::network)
            made.characters = text_of_an_item(made.held);
        return made.word;
    }
    [[nodiscard]] auto words() const { return constants_ | std::views::transform(&constant::word); }
    [[nodiscard]] auto values() const { return constants_ | std::views::transform(&constant::held); }

    /// The characters of a constant that is a text or bytes, and nothing for every other one.
    [[nodiscard]] std::optional<std::string_view> characters_of(std::string_view text) const
    {
        const auto found = std::ranges::find(constants_, text, &constant::word);
        if (found == constants_.end())
            return text;
        return family_of(found->held) == family::text ? std::optional<std::string_view>{found->characters}
                                                      : std::nullopt;
    }
    /// The value for a field of this kind, or nothing where the text is no such word.
    [[nodiscard]] std::optional<value> value_for(const value &field, std::string_view text) const
    {
        const auto found = std::ranges::find(constants_, text, &constant::word);
        if (found == constants_.end())
            return std::nullopt;
        if (!are_of_one_kind(field, found->held))
            throw std::invalid_argument{
                std::format("{} is no value of the type of the field", edn_of(found->held))};
        // A name is a text in one record and a byte string in the next one.
        if (std::holds_alternative<std::string_view>(field))
            return std::string_view{found->characters};
        if (std::holds_alternative<bytes>(field))
            return std::as_bytes(std::span{found->characters});
        return found->held;
    }
    /// The characters of a text, of bytes and of a network, and every other text as it is.
    [[nodiscard]] std::string_view characters_of_the_pattern(std::string_view text) const
    {
        const auto found = std::ranges::find(constants_, text, &constant::word);
        if (found == constants_.end())
            return text;
        if (found->characters.empty() && family_of(found->held) != family::text)
            throw std::invalid_argument{std::format("{} is no pattern for like", edn_of(found->held))};
        return found->characters;
    }

  private:
    struct constant {
        std::string word;
        owned_value item;
        value held;
        std::string characters;
    };
    std::deque<constant> constants_;
    std::random_device chance_;
};

/// Every kind has an order here, because SQLite asks for nothing else. The kinds with no order of their own
/// have the one of their bytes (RFC 8949, section 4.2.1). For the addresses of one version it is the order of
/// the numbers.
std::strong_ordering order_in_sql(const value &left, const value &right)
{
    if (are_equal(left, right))
        return std::strong_ordering::equal;
    const auto characters_of_the_item = [](const value &one) -> std::optional<std::string_view> {
        const auto *const other = std::get_if<other_item>(&one);
        return other == nullptr ? std::nullopt : std::optional{std::string_view{other->item}};
    };
    const std::optional<std::string_view> one = characters_of_the_item(left);
    const std::optional<std::string_view> other = characters_of_the_item(right);
    if (one && other)
        return *one <=> *other;
    const auto *const first = std::get_if<cbor::ip_address>(&left);
    const auto *const second = std::get_if<cbor::ip_address>(&right);
    if (first == nullptr || second == nullptr)
        return order_of(left, right);
    // The tag of version 4 is the smaller number.
    if (first->is_v4() != second->is_v4())
        return first->is_v4() ? std::strong_ordering::less : std::strong_ordering::greater;
    return order_of(first->octets(), second->octets());
}

/// One field that the condition names.
class column
{
  public:
    /// `number` counts from 1.
    column(std::string name, std::size_t number) : name_{std::move(name)}, field_{name_}, number_{number} {}
    column(const column &) = delete;
    column &operator=(const column &) = delete;
    ~column() = default;

    [[nodiscard]] const std::string &name() const noexcept { return name_; }
    [[nodiscard]] std::size_t number() const noexcept { return number_; }
    [[nodiscard]] std::string collation() const { return std::format("typed{}", number_); }
    [[nodiscard]] bool has_come() const noexcept { return has_come_; }
    [[nodiscard]] const field_name &field() const noexcept { return field_; }

    /// Nothing where the record does not have the field.
    const std::optional<owned_value> &value_in(std::span<const char> item)
    {
        if (!is_read_)
            read(item);
        return value_;
    }
    /// The value as SQLite sees it where it is no number.
    [[nodiscard]] std::string_view text() const noexcept { return text_; }

    [[nodiscard]] bool is_a_number() const noexcept { return family_ == family::number; }

    void take_the_next_record() noexcept { is_read_ = false; }

    /// Both are texts of this column or of the condition. The kind of the field says what they mean.
    std::strong_ordering order(std::span<const char> item, const constants_in_edn &named,
                               std::string_view left, std::string_view right)
    {
        // SQLite sorts a list when it needs it first, and that can be before it asks for the field.
        if (!value_in(item)) {
            // This record has no such field, so these are constants of a list, which SQLite sorts once.
            was_sorted_as_text_ = true;
            const std::optional<std::string_view> one = named.characters_of(left);
            const std::optional<std::string_view> other = named.characters_of(right);
            if (!one || !other)
                throw_that_no_list_can_be_read();
            return *one <=> *other;
        }
        const value &field = held_in(value_).held;
        if (const auto *const fraction = std::get_if<double>(&field))
            return order_of_a_fraction(*fraction, named, left, right);
        if (constants_.size() > greatest_count_of_constants)
            constants_.clear();
        const auto meaning = [&](std::string_view text) {
            const std::optional<value> one = named.value_for(field, text);
            return one ? *one : meaning_of(text, field);
        };
        return order_in_sql(meaning(left), meaning(right));
    }

  private:
    [[noreturn]] void throw_that_no_list_can_be_read() const
    {
        throw std::invalid_argument{std::format(
            "the first record has no {:?}, so a list cannot be read for it: use = and or", name_)};
    }

    /// SQLite makes a text of 15 digits of the field, so the text says only which side the field is.
    [[nodiscard]] std::strong_ordering order_of_a_fraction(double field, const constants_in_edn &named,
                                                           std::string_view left,
                                                           std::string_view right) const
    {
        const auto number = [&](std::string_view text) {
            const value held = named.value_for(field, text).value_or(literal_from(text));
            if (const auto *const one = std::get_if<double>(&held))
                return *one;
            throw std::invalid_argument{std::format("{:?} is no value of the type of the field", text)};
        };
        const double shown = number(std::format("{:.15g}", field));
        const double one = number(left);
        const double other = number(right);
        if (one == shown && (other != shown || field == shown))
            return std::strong_order(field, other);
        if (other == shown && one != shown)
            return std::strong_order(one, field);
        throw std::invalid_argument{std::format(
            "{:?} is a number with a fraction, which compares with one number and not with a list", name_)};
    }
    static value literal_from(std::string_view text)
    {
        const std::optional<double> number = number_from<double>(text);
        return number ? value{*number} : value{nullptr};
    }

    struct constant {
        value meaning;
        owned_value memory;
    };
    static constexpr std::size_t greatest_count_of_constants = 256;

    void read(std::span<const char> item)
    {
        is_read_ = true;
        const std::size_t kind_before = kind_;
        value_ = field_.find_in(item);
        has_come_ = has_come_ || value_.has_value();
        value_ = without_the_secret(std::move(value_));
        if (!value_)
            return;
        kind_ = value_->held.index();
        if (kind_ != kind_before)
            constants_.clear();
        const family now = family_of(value_->held);
        if (family_.value_or(now) != now)
            throw std::invalid_argument{
                std::format("the kind of {:?} is not the same in every record", name_)};
        if (was_sorted_as_text_ && now != family::text)
            throw_that_no_list_can_be_read();
        family_ = now;
        text_ = text_for_sqlite(value_->held);
    }

    value meaning_of(std::string_view text, const value &field)
    {
        if (text == text_)
            return field;
        // SQLite has no bool. Its `true` is 1.
        if (std::holds_alternative<bool>(field) && (text == "0" || text == "1"))
            return text == "1";
        const auto known = constants_.find(text);
        if (known != constants_.end())
            return known->second.meaning;
        const auto [place, is_new] = constants_.try_emplace(std::string{text});
        constant &made = place->second;
        try {
            made.meaning = literal_for(field, place->first, made.memory);
            if (!are_of_one_kind(field, made.meaning))
                throw std::invalid_argument{std::format("{:?} is no value of the type of the field", text)};
        } catch (...) {
            constants_.erase(place);
            throw;
        }
        return made.meaning;
    }

    std::string name_;
    std::optional<std::size_t> cell_before_;
    field_name field_;
    std::size_t number_;
    bool is_read_ = false;
    bool has_come_ = false;
    std::size_t kind_ = std::variant_npos;
    bool was_sorted_as_text_ = false;
    std::optional<owned_value> value_;
    std::optional<family> family_;
    std::string text_;
    /// The values point into the keys and into the memory beside them, and a map never moves these.
    std::map<std::string, constant, std::less<>> constants_;
};

/// SQLite passes a number of 8 bits beside a value: the number of its column, or this one behind `ip(...)`.
constexpr std::uint8_t number_of_an_address = 255;
/// A column of tuql that `like` does not take: a number, a time, a list.
constexpr std::uint8_t number_of_no_text = 254;

/// The table `r`. The program has one, and so no pointer of SQLite is ever cast to one of ours.
class stream_table
{
  public:
    [[nodiscard]] sqlite3_vtab *for_sqlite() noexcept { return &for_sqlite_; }
    [[nodiscard]] sqlite3_vtab_cursor *cursor() noexcept { return &cursor_; }

    void read_from(std::istream &input) { input_.emplace(input, plain_text::is_lines); }
    [[nodiscard]] std::span<const char> record() const { return held_in(item_); }

    column &add(std::string name)
    {
        if (columns_.size() == number_of_no_text - 1)
            throw std::invalid_argument{"the condition names too many fields"};
        column &made = columns_.emplace_back(std::move(name), columns_.size() + 1);
        return made;
    }
    [[nodiscard]] constants_in_edn &constants() noexcept { return constants_; }
    [[nodiscard]] std::deque<column> &columns() noexcept { return columns_; }

    /// SQLite takes `Size` and `size` as one name, and a record can have both. So a name that stands in the
    /// condition in another spelling must not be a field as well.
    void look_for_other_spellings(const std::vector<std::string> &words)
    {
        const auto small = [](char each) { return std::tolower(each, std::locale::classic()); };
        for (const column &each : columns_)
            for (const std::string &word : words)
                if (word != each.name() && std::ranges::equal(word, each.name(), {}, small, small))
                    other_spellings_.emplace_back(word, other_spellings_.size());
    }

    void start()
    {
        if (std::exchange(has_started_, true))
            throw std::invalid_argument{"the input can be read only once"};
        next();
    }
    void next()
    {
        if (!input_)
            throw std::logic_error{"the table has no input"};
        item_ = input_->next();
        std::ranges::for_each(columns_, &column::take_the_next_record);
        std::ranges::for_each(other_spellings_, &column::take_the_next_record);
        if (!item_)
            return;
        // `1 or sise > 5` never asks for the field, and the typing mistake is an error too.
        for (column &each : columns_ | std::views::filter(std::not_fn(&column::has_come)))
            each.value_in(*item_);
        for (column &each : other_spellings_)
            if (each.value_in(*item_))
                throw std::invalid_argument{std::format(
                    "SQL takes {:?} and another spelling of it as one name, and the record has both",
                    each.name())};
    }
    [[nodiscard]] const std::optional<std::span<const char>> &item() const noexcept { return item_; }
    void throw_where_a_field_never_came() const
    {
        for (const column &each : columns_)
            if (had_a_record_ && !each.has_come())
                each.field().throw_that_no_record_has_it();
        for (const auto &[name, has_found_one] : searches_)
            if (!has_found_one)
                throw std::invalid_argument{std::format("{} found nothing in any text", name)};
    }

    /// A search in a text, such as `ip(text)`. One that never finds anything is an error at the end.
    void note_the_search(std::string_view name, bool has_found_one)
    {
        bool &before = searches_.try_emplace(name, false).first->second;
        before = before || has_found_one;
    }

    /// No exception goes through the code of SQLite. The first one is kept until SQLite has returned.
    template <class Work> int guard(const Work &work) noexcept
    {
        try {
            work();
            had_a_record_ = had_a_record_ || item_.has_value();
            return SQLITE_OK;
        } catch (...) {
            if (!fault_)
                fault_ = std::current_exception();
            return SQLITE_ERROR;
        }
    }
    [[nodiscard]] bool has_a_fault() const noexcept { return fault_ != nullptr; }
    void throw_the_fault()
    {
        if (fault_)
            std::rethrow_exception(std::exchange(fault_, nullptr));
    }

    [[nodiscard]] const like_pattern &pattern(std::string_view text)
    {
        const auto known = std::ranges::find(patterns_, text, &pattern_with_its_text::text);
        if (known != patterns_.end())
            return known->pattern;
        constexpr std::size_t greatest_count = 16;
        if (patterns_.size() == greatest_count)
            patterns_.clear();
        return patterns_.emplace_back(std::string{text}).pattern;
    }

  private:
    struct pattern_with_its_text {
        explicit pattern_with_its_text(std::string of) : text{std::move(of)}, pattern{text} {}
        std::string text;
        like_pattern pattern;
    };

    sqlite3_vtab for_sqlite_{};
    sqlite3_vtab_cursor cursor_{};
    std::optional<item_reader> input_;
    std::optional<std::span<const char>> item_;
    bool has_started_ = false;
    bool had_a_record_ = false;
    std::deque<column> columns_;
    std::deque<column> other_spellings_;
    constants_in_edn constants_;
    std::list<pattern_with_its_text> patterns_;
    std::map<std::string_view, bool> searches_;
    std::exception_ptr fault_;
};

stream_table &table()
{
    static stream_table one;
    return one;
}

/// SQLite copies a value that has such a function before it keeps it.
void release_nothing(void * /*value*/) noexcept {}

void give(sqlite3_context *destination, column &from)
{
    const std::optional<owned_value> &held = from.value_in(table().record());
    if (!held)
        return;
    const auto give_the_text = [&] {
        sqlite3_result_text64(destination, from.text().data(), from.text().size(), release_nothing,
                              SQLITE_UTF8);
    };
    std::visit(
        [&]<class T>(const T &one) {
            if constexpr (whole_number<T>) {
                if (std::in_range<sqlite3_int64>(one))
                    sqlite3_result_int64(destination, sqlite3_int64{std::bit_cast<std::int64_t>(one)});
                else
                    give_the_text();
            } else if constexpr (std::same_as<T, bool>) {
                sqlite3_result_int(destination, one ? 1 : 0);
            } else if constexpr (std::same_as<T, double>) {
                // What is not a number is NULL there: it fits no comparison (IEEE 754).
                sqlite3_result_double(destination, one);
            } else {
                give_the_text();
            }
        },
        held->held);
    sqlite3_result_subtype(destination, std::uint8_t(from.number()));
}

int compare(void *which, int size_of_left, const void *left, int size_of_right, const void *right) noexcept
{
    std::strong_ordering order = std::strong_ordering::equal;
    table().guard([&] {
        const auto is_it = [which](const column &each) { return &each == which; };
        order = std::ranges::find_if(table().columns(), is_it)
                    ->order(table().record(), table().constants(), text_at(left, size_of_left),
                            text_at(right, size_of_right));
    });
    if (order == std::strong_ordering::equal)
        return 0;
    return order == std::strong_ordering::less ? -1 : 1;
}

/// `x like y`, with the same patterns as `where x like y`. A column brings its number along, and with it the
/// kind of the field.
void like(sqlite3_context *destination, int count, sqlite3_value **given) noexcept
{
    const int result = table().guard([&] {
        const std::span both{given, std::bit_cast<unsigned>(count)};
        if (both.size() != 2)
            throw std::invalid_argument{"like has no escape: \\ takes the next character as it is"};
        if (std::ranges::contains(both, SQLITE_NULL, sqlite3_value_type))
            return;
        const like_pattern &pattern =
            table().pattern(table().constants().characters_of_the_pattern(text_of(both.front())));
        const auto from = std::ranges::find(table().columns(),
                                            std::size_t{sqlite3_value_subtype(both.back())}, &column::number);
        const auto whole = [&]() -> value {
            const std::string_view text = text_of(both.back());
            if (sqlite3_value_subtype(both.back()) == number_of_an_address)
                return whole_text_as<cbor::ip_address>(text).value();
            if (sqlite3_value_subtype(both.back()) == number_of_no_text)
                throw std::invalid_argument{"like takes a text or an address, and no other kind of field"};
            if (from == table().columns().end())
                return text;
            const value field = held_in(from->value_in(table().record())).held;
            // The number of the column goes through a cast too, and a cast makes a text of a number.
            const auto *const large = std::get_if<std::uint64_t>(&field);
            const bool was_cast = from->is_a_number() && sqlite3_value_type(both.back()) == SQLITE_TEXT &&
                                  (large == nullptr || std::in_range<sqlite3_int64>(*large));
            return was_cast ? value{text} : field;
        };
        sqlite3_result_int(destination, pattern.fits(whole()) ? 1 : 0);
    });
    if (result != SQLITE_OK)
        sqlite3_result_error_code(destination, result);
}

/// The first `T` in the text that starts where a word starts. The library says whether a `T` stands there and
/// ends there, so `1.2.3.4.5` holds no address.
template <class T> std::optional<T> first_in(std::string_view text)
{
    const auto goes_on = [](char each) {
        return std::isalnum(each, std::locale::classic()) || each == '_' || each == '.' || each == ':';
    };
    for (bool is_inside = false; !text.empty(); text.remove_prefix(1)) {
        T found{};
        if (!is_inside && goes_on(text.front()))
            if (const cbor::decode_result read = cbor::from_chars(text, found))
                return found;
        is_inside = goes_on(text.front());
    }
    return std::nullopt;
}

struct found_text {
    std::string text;
    std::uint8_t subtype = 0;
};

std::optional<found_text> address_in(std::string_view text)
{
    return first_in<cbor::ip_address>(text).transform([](const cbor::ip_address &one) {
        return found_text{text_of_an_item(one), number_of_an_address};
    });
}

/// The time of the day as the text writes it, in the form of `time()`: `05:00:00`, and `05:00:00.25`.
std::optional<found_text> clock_in(std::string_view text)
{
    return first_in<cbor::date_time>(text).transform([](const cbor::date_time &one) {
        const auto clock = one.local - std::chrono::floor<std::chrono::days>(one.local);
        const auto whole = std::chrono::floor<std::chrono::seconds>(clock);
        if (clock == whole)
            return found_text{std::format("{:%T}", whole)};
        std::string shown = std::format("{:%T}", clock);
        shown.erase(shown.find_last_not_of('0') + 1);
        return found_text{shown};
    });
}

std::optional<found_text> day_in(std::string_view text)
{
    return first_in<cbor::date_time>(text).transform([](const cbor::date_time &one) {
        return found_text{std::format("{:%F}", std::chrono::floor<std::chrono::days>(one.local))};
    });
}

struct search {
    const char *name;
    std::optional<found_text> (*work)(std::string_view);
};
constexpr std::array searches{search{"ip", address_in}, search{"clock", clock_in}, search{"day", day_in}};

template <std::size_t Which>
void search_in_a_text(sqlite3_context *destination, int count, sqlite3_value **given) noexcept
{
    static constexpr search one = searches.at(Which);
    const int result = table().guard([&] {
        const std::span all{given, std::bit_cast<unsigned>(count)};
        if (sqlite3_value_type(all.front()) == SQLITE_NULL)
            return;
        const std::optional<found_text> found = one.work(text_of(all.front()));
        table().note_the_search(one.name, found.has_value());
        if (!found)
            return;
        sqlite3_result_text64(destination, found->text.data(), found->text.size(), SQLITE_TRANSIENT,
                              SQLITE_UTF8);
        sqlite3_result_subtype(destination, found->subtype);
    });
    if (result != SQLITE_OK)
        sqlite3_result_error_code(destination, result);
}

/// The functions of SQLite that only compute. Every other one is refused.
constexpr auto functions_that_only_compute = std::to_array<std::string_view>(
    {"abs",          "avg",        "count",        "dense_rank",   "group_concat",
     "rank",         "row_number", "sum",          "total",

     "ceil",         "ceiling",    "char",         "clock",        "coalesce",
     "concat",       "concat_ws",  "current_date", "current_time", "current_timestamp",
     "date",         "datetime",   "day",          "floor",        "format",
     "glob",         "hex",        "ifnull",       "iif",          "instr",
     "ip",           "julianday",  "length",       "like",         "lower",
     "ltrim",        "max",        "min",          "mod",          "nullif",
     "octet_length", "printf",     "replace",      "round",        "rtrim",
     "sign",         "strftime",   "substr",       "substring",    "time",
     "timediff",     "trim",       "typeof",       "unhex",        "unicode",
     "unixepoch",    "upper"});

/// A name in double quotes, where a quote stands twice.
std::string name_in_sql(std::string_view name)
{
    return in_quotes(name, '"');
}

/// What every value of a column is. A column that has no value anywhere has none, and one with two kinds is
/// mixed, which is an error where the statement reads it.
enum class column_kind : std::uint8_t { none, number, logic, text, time, address, network, item, mixed };

column_kind kind_of_a_value(const value &held)
{
    if (std::holds_alternative<cbor::ip_address>(held))
        return column_kind::address;
    if (const auto *const item = std::get_if<other_item>(&held))
        return item->kind == other_kind::network ? column_kind::network : column_kind::item;
    switch (family_of(held)) {
    case family::number:
        return column_kind::number;
    case family::logic:
        return column_kind::logic;
    case family::text:
        return column_kind::text;
    case family::time:
        return column_kind::time;
    case family::other:
        return column_kind::none;
    }
    std::unreachable();
}

value meaning_as_a_time(std::string_view text)
{
    if (const std::optional<time_point> read = time_from(text))
        return *read;
    throw std::invalid_argument{std::format("{:?} is no time", text)};
}
value meaning_as_an_address(std::string_view text)
{
    if (const std::optional<cbor::ip_address> read = whole_text_as<cbor::ip_address>(text))
        return *read;
    throw std::invalid_argument{std::format("{:?} is no address", text)};
}

/// The number as SQLite has it, where it is one. std::trunc gives a double for every number.
std::optional<double> number_in(const value &held)
{
    return std::visit(
        []<class T>(const T &one) -> std::optional<double> {
            if constexpr (whole_number<T>)
                return std::trunc(one);
            else if constexpr (std::same_as<T, double>)
                return one;
            else if constexpr (std::same_as<T, bool>)
                return one ? 1 : 0;
            else
                return std::nullopt;
        },
        held);
}

/// One field of the records of a source.
class stored_column
{
  public:
    /// A key of the record itself, or a path into it such as `user.name`.
    enum class place : std::uint8_t { key, path };
    stored_column(std::string name, place where)
        : name_{std::move(name)}, field_{where == place::path ? field_name{name_} : field_name::of_the_key(name_)}
    {
    }
    stored_column(const stored_column &) = delete;
    stored_column &operator=(const stored_column &) = delete;
    ~stored_column() = default;

    [[nodiscard]] const std::string &name() const noexcept { return name_; }
    [[nodiscard]] column_kind kind() const noexcept { return kind_; }
    [[nodiscard]] bool has_a_text() const noexcept { return has_a_text_; }
    /// Whether SQLite has a number for the field.
    [[nodiscard]] bool is_a_number() const noexcept
    {
        return kind_ == column_kind::number || kind_ == column_kind::logic;
    }
    /// How SQLite has to compare the field, so that equal values have one hash.
    [[nodiscard]] std::string_view collation_of_the_index() const noexcept
    {
        if (kind_ == column_kind::time)
            return "typed_time";
        return kind_ == column_kind::address ? "typed_address" : "BINARY";
    }
    [[nodiscard]] bool can_have_an_index() const noexcept
    {
        return kind_ != column_kind::none && kind_ != column_kind::mixed;
    }
    /// The hash of a value that SQLite compares with the field. A time and an address can be written in more
    /// than one way, so what they mean has the hash. A text that is none is an error, as in the comparison.
    [[nodiscard]] std::size_t hash_of(std::string_view text) const
    {
        if (kind_ == column_kind::time)
            return std::hash<std::string>{}(text_for_sqlite(meaning_as_a_time(text)));
        if (kind_ == column_kind::address)
            return std::hash<std::string>{}(text_for_sqlite(meaning_as_an_address(text)));
        return std::hash<std::string_view>{}(text);
    }
    /// Two whole numbers can have one double. That gives SQLite a row too many to compare, and never one too
    /// few.
    [[nodiscard]] static std::size_t hash_of(double number) { return std::hash<double>{}(number); }
    [[nodiscard]] std::size_t hash_of(const value &held) const
    {
        const std::optional<double> number = number_in(held);
        return number ? hash_of(*number) : hash_of(std::string_view{text_for_sqlite(held)});
    }

    void learn_from(const std::optional<owned_value> &found)
    {
        if (found)
            learn(kind_of_a_value(found->held), std::holds_alternative<std::string_view>(found->held));
    }
    /// Only a first value, and one of another kind, says something new.
    void learn_from(const cell_on_the_wire &cell)
    {
        if (cell_before_ == cell.index())
            return;
        // A secret can be a hidden one, and an item can be `undefined`, so these two are asked each time.
        const bool always_says_the_same = !std::holds_alternative<secret_view>(cell) && !std::holds_alternative<item_on_the_wire>(cell);
        cell_before_ = always_says_the_same ? std::optional{cell.index()} : std::nullopt;
        learn_from(without_the_secret(owned_value{value_of(cell)}));
    }
    /// What the struct of a record says of every value of the field.
    void learn_from(sort_of_value sort)
    {
        const auto kind = [sort] {
            switch (sort) {
            case sort_of_value::number:
                return column_kind::number;
            case sort_of_value::logic:
                return column_kind::logic;
            case sort_of_value::text:
            case sort_of_value::byte_string:
                return column_kind::text;
            case sort_of_value::time:
                return column_kind::time;
            case sort_of_value::address:
                return column_kind::address;
            case sort_of_value::list:
                return column_kind::item;
            }
            std::unreachable();
        };
        learn(kind(), sort == sort_of_value::text);
    }
    [[nodiscard]] std::optional<owned_value> value_in(std::span<const char> item) const
    {
        return without_the_secret(field_.find_in(item));
    }
    /// The column as SQL declares it. A number needs no collation, because SQLite has 64 bits for it too.
    [[nodiscard]] std::string declaration() const
    {
        const auto type = [this]() -> std::string_view {
            switch (kind_) {
            case column_kind::number:
            case column_kind::logic:
                return "numeric";
            case column_kind::time:
                return "text collate typed_time";
            case column_kind::address:
                return "text collate typed_address";
            case column_kind::none:
            case column_kind::mixed:
            case column_kind::text:
            case column_kind::network:
            case column_kind::item:
                return "text";
            }
            std::unreachable();
        };
        return std::format("{} {}", name_in_sql(name_), type());
    }

  private:
    void learn(column_kind now, bool is_a_text)
    {
        has_a_text_ = has_a_text_ || is_a_text;
        if (kind_ == column_kind::none)
            kind_ = now;
        else if (kind_ != now && now != column_kind::none)
            kind_ = column_kind::mixed;
    }

    std::string name_;
    std::optional<std::size_t> cell_before_;
    field_name field_;
    column_kind kind_ = column_kind::none;
    bool has_a_text_ = false;
};

/// Finds the rows that have a value: the rows whose hash falls into one bucket are a chain. SQLite compares
/// each row that comes out of it, so a row too many does no harm. A row too few would.
class hash_index
{
  public:
    static constexpr std::size_t no_row = std::numeric_limits<std::size_t>::max();

    /// One hash for each row, and nothing for a row with no value.
    explicit hash_index(std::vector<std::optional<std::size_t>> hashes)
        : hashes_{std::move(hashes)}, first_(std::bit_ceil(hashes_.size()), no_row),
          next_(hashes_.size(), no_row)
    {
        // From the last row to the first, so that a chain has the order of the rows.
        for (const auto &[row, hash] : hashes_ | std::views::enumerate | std::views::reverse) {
            if (!hash)
                continue;
            const std::size_t place = std::bit_cast<std::size_t>(row);
            next_.at(place) = std::exchange(bucket(*hash), place);
        }
    }
    [[nodiscard]] std::size_t first_with(std::size_t hash) { return with_the_hash(bucket(hash), hash); }
    [[nodiscard]] std::size_t next_with(std::size_t row, std::size_t hash) const
    {
        return with_the_hash(next_.at(row), hash);
    }

  private:
    [[nodiscard]] std::size_t &bucket(std::size_t hash) { return first_.at(hash % first_.size()); }
    [[nodiscard]] std::size_t with_the_hash(std::size_t row, std::size_t hash) const
    {
        while (row != no_row && hashes_.at(row) != hash)
            row = next_.at(row);
        return row;
    }

    std::vector<std::optional<std::size_t>> hashes_;
    std::vector<std::size_t> first_;
    std::vector<std::size_t> next_;
};

/// `a.b[0].c` and `stdin.a.b[0].c` as a path of RFC 9535. Each key stands in quotes, so it can have a hyphen in it.
std::string path_to_the_list(std::string_view list)
{
    constexpr std::string_view of_the_input = "stdin.";
    if (list.starts_with(of_the_input))
        list.remove_prefix(of_the_input.size());
    std::string made = "$";
    for (const auto part : list | std::views::split('.')) {
        const std::string_view whole{part};
        const std::string_view key = whole.substr(0, whole.find('['));
        std::format_to(std::back_inserter(made), "[\"{}\"]{}", key, whole.substr(key.size()));
    }
    if (foreign::fault_of_the_path(made))
        throw std::invalid_argument{std::format("{:?} names no list of the input", list)};
    return made;
}

/// All the records of one command. SQLite can read them as often as a join needs it.
class source
{
  public:
    /// `room` is the count of bytes that all the sources can still take.
    source(std::string table, const std::string &command, std::size_t &room)
        : table_{std::move(table)}, command_{command}
    {
        const std::vector<std::string> words = words_of_an_allowed_command(command_);
        running_original tool{words};
        item_reader input{tool.output()};
        take_all_of(input, room);
        tool.finish();
        learn_the_fields();
    }
    /// The records of the pipe, or the lines of a text.
    source(std::istream &from, std::size_t &room) : table_{name_of_the_input}, command_{"the input"}
    {
        item_reader input{from, plain_text::is_lines};
        take_all_of(input, room);
        learn_the_fields();
    }
    /// A list in the records of the input. Each of its items is a record here.
    source(std::string table, const source &input, const std::string &list, std::size_t &room)
        : table_{std::move(table)}, command_{list}
    {
        const std::string path = path_to_the_list(list);
        bool has_come = input.items_.empty();
        for (const std::pmr::vector<char> &item : input.items_) {
            const auto found = foreign::list_at(with_its_names(item), path);
            has_come = has_come || found;
            for (const std::vector<char> &each : found.value_or(std::vector<std::vector<char>>{}))
                keep(each, room);
        }
        if (!has_come)
            throw std::invalid_argument{std::format("the input has no list {:?}", list)};
        learn_the_fields();
    }
    source(const source &) = delete;
    source &operator=(const source &) = delete;
    ~source() = default;

    [[nodiscard]] const std::string &table() const noexcept { return table_; }
    [[nodiscard]] const std::string &command() const noexcept { return command_; }
    [[nodiscard]] sqlite3_vtab *for_sqlite() noexcept { return &for_sqlite_; }
    [[nodiscard]] const std::pmr::vector<std::pmr::vector<char>> &items() const noexcept { return items_; }
    [[nodiscard]] const std::deque<stored_column> &columns() const noexcept { return columns_; }

    /// The index of the column. It is made at the second search in the column, because the first one costs no
    /// more without it.
    hash_index *index_for(std::size_t wanted)
    {
        const stored_column &from = columns_.at(wanted);
        if (searched_.insert(wanted).second)
            return nullptr;
        const auto known = indexes_.find(wanted);
        if (known != indexes_.end())
            return &known->second;
        std::vector<std::optional<std::size_t>> hashes;
        hashes.reserve(items_.size());
        for (const std::pmr::vector<char> &item : items_) {
            const std::optional<owned_value> held = from.value_in(item);
            hashes.push_back(held ? std::optional{from.hash_of(held->held)} : std::nullopt);
        }
        return &indexes_.try_emplace(wanted, std::move(hashes)).first->second;
    }

    /// Says whether the source has the column now. Where it has no record, nobody knows its fields.
    bool add_the_path(const std::string &path)
    {
        if (std::ranges::contains(columns_, path, &stored_column::name))
            return false;
        stored_column &made = columns_.emplace_back(path, stored_column::place::path);
        for (const std::pmr::vector<char> &item : items_)
            made.learn_from(made.value_in(item));
        if (items_.empty() || made.kind() != column_kind::none)
            return true;
        columns_.pop_back();
        return false;
    }

  private:
    void take_all_of(item_reader &input, std::size_t &room)
    {
        while (const std::optional<std::span<const char>> item = input.next())
            keep(*item, room);
    }
    void keep(std::span<const char> item, std::size_t &room)
    {
        if (item.size() > room)
            throw std::runtime_error{"the tables of the statement hold more than 256 MiB"};
        room -= item.size();
        items_.emplace_back(std::from_range, item);
    }
    void learn_the_fields()
    {
        for (const std::pmr::vector<char> &item : items_)
            learn_the_fields_of(item);
    }
    void learn_the_fields_of(std::span<const char> item)
    {
        if (const format_of_a_record *const format = format_of(item)) {
            // One value says all of a field with a sort. A field that no record has is no column.
            std::vector<bool> &is_known = known_fields_[format->tag];
            is_known.resize(format->names.size());
            for (const auto &[name, reader, sort, known] :
                 std::views::zip(format->names, format->readers, format->sorts, is_known)) {
                if (known)
                    continue;
                const owned_value held = reader(item);
                if (std::holds_alternative<std::nullptr_t>(held.held))
                    continue;
                known = sort.has_value();
                if (sort)
                    column_with(name).learn_from(*sort);
                else
                    column_with(name).learn_from(without_the_secret(reader(item)));
            }
            return;
        }
        // The records of one shape have the same names, so the columns are looked for once.
        static free_record one;
        read_the_whole(item, one);
        if (shape_before_ != one.shape) {
            const std::shared_ptr<const shape_of_a_record> &shape = shape_with(one.shape);
            if (shape->keys.empty() && !one.cells.empty())
                throw std::runtime_error{std::format("{} gave an item that is no record", command_)};
            shape_before_ = one.shape;
            columns_of_the_shape_.clear();
            for (const owned_value &key : shape->keys) {
                const auto *const name = std::get_if<std::string_view>(&key.held);
                const bool has_a_name = name != nullptr && !name->empty() && !name->contains('\0');
                columns_of_the_shape_.push_back({has_a_name ? std::string{*name} : std::string{}, nullptr});
            }
        }
        for (auto &&[known, cell] : std::views::zip(columns_of_the_shape_, one.cells)) {
            if (known.name.empty() || std::holds_alternative<std::monostate>(cell))
                continue;
            if (known.column == nullptr)
                known.column = &column_with(known.name);
            known.column->learn_from(cell);
        }
    }
    [[nodiscard]] stored_column &column_with(std::string_view name)
    {
        const auto known = std::ranges::find(columns_, name, &stored_column::name);
        return known != columns_.end() ? *known
                                       : columns_.emplace_back(std::string{name}, stored_column::place::key);
    }

    std::string table_;
    std::string command_;
    sqlite3_vtab for_sqlite_{};
    /// The records stand behind each other, and go all at once.
    std::pmr::monotonic_buffer_resource memory_;
    std::pmr::vector<std::pmr::vector<char>> items_{&memory_};
    std::deque<stored_column> columns_;
    std::map<std::uint64_t, std::vector<bool>> known_fields_;
    std::optional<std::uint64_t> shape_before_;
    /// A key that cannot be the name of a column has the empty name.
    struct column_of_a_shape {
        std::string name;
        stored_column *column;
    };
    std::vector<column_of_a_shape> columns_of_the_shape_;
    std::set<std::size_t> searched_;
    std::map<std::size_t, hash_index> indexes_;
};

/// One place in a source. A table that stands twice in a statement has two of them.
struct place_in_a_source {
    sqlite3_vtab_cursor for_sqlite{};
    source *from = nullptr;
    std::size_t row = 0;
    /// Where it is there, only the rows with this hash come.
    const hash_index *index = nullptr;
    std::size_t hash = 0;

    /// Goes to the first row whose column can be equal to the value.
    void search(std::size_t column, sqlite3_value *wanted)
    {
        index = nullptr;
        const int type = sqlite3_value_type(wanted);
        // Nothing is equal to NULL.
        if (type == SQLITE_NULL)
            return go_to(from->items().size());
        // Beside a number, SQLite takes the text "05" for 5, so only like and like go through the index. A
        // whole number that is too great for SQLite is a text there, and it has more digits than this.
        const stored_column &searched = from->columns().at(column);
        const bool is_a_number = type == SQLITE_INTEGER || type == SQLITE_FLOAT;
        const std::string_view text = type == SQLITE_TEXT ? text_of(wanted) : std::string_view{};
        constexpr std::size_t digits = std::numeric_limits<std::int64_t>::digits10;
        if (is_a_number != searched.is_a_number() || type == SQLITE_BLOB ||
            (text.size() > digits && number_from<double>(text)))
            return go_to(0);
        hash_index *const made = from->index_for(column);
        if (made == nullptr)
            return go_to(0);
        index = made;
        hash = is_a_number ? stored_column::hash_of(sqlite3_value_double(wanted)) : searched.hash_of(text);
        go_to(made->first_with(hash));
    }
    void go_on() { go_to(index == nullptr ? row + 1 : index->next_with(row, hash)); }
    void go_to(std::size_t wanted) { row = wanted; }
};

/// All that a statement of tuql reads. SQLite gives back the addresses that it got here, and they are found
/// again by comparing them, with no cast.
struct sources_of_a_statement {
    std::deque<source> all;
    std::list<place_in_a_source> places;
    std::size_t room = greatest_size_of_a_text;
};
sources_of_a_statement &sources()
{
    static sources_of_a_statement one;
    return one;
}
bool is_a_source(std::string_view name)
{
    return std::ranges::contains(sources().all, name, &source::table);
}
template <class Range, class Member, class Address>
auto &with_the_address(Range &range, Member member, const Address *wanted)
{
    const auto found =
        std::ranges::find_if(range, [&](auto &each) { return std::invoke(member, each) == wanted; });
    if (found == range.end())
        throw std::logic_error{"SQLite gave an address that it did not get here"};
    return *found;
}
place_in_a_source &place_of(const sqlite3_vtab_cursor *cursor)
{
    return with_the_address(sources().places, [](auto &each) { return &each.for_sqlite; }, cursor);
}

/// SQLite asks here for each thing that the condition would do.
int allow(void * /*nothing*/, int action, const char *of, const char *name, const char * /*schema*/,
          const char * /*trigger*/) noexcept
{
    const int result = table().guard([&] {
        const std::string_view first = of == nullptr ? "" : of;
        const std::string_view second = name == nullptr ? "" : name;
        if (action == SQLITE_SELECT)
            return;
        if (action == SQLITE_READ && (first == "r" || is_a_source(first))) {
            if (second == "ROWID" && !std::ranges::contains(table().columns(), second, &column::name))
                throw std::invalid_argument{"rowid is a name of SQLite, and no field"};
            return;
        }
        if (action == SQLITE_FUNCTION) {
            if (std::ranges::contains(functions_that_only_compute, second))
                return;
            throw std::invalid_argument{std::format("the function {} is not allowed", second)};
        }
        throw std::invalid_argument{"SQL can only read the fields of a record here"};
    });
    return result == SQLITE_OK ? SQLITE_OK : SQLITE_DENY;
}

int connect(sqlite3 *database, void * /*nothing*/, int /*count*/, const char *const * /*arguments*/,
            sqlite3_vtab **made, char ** /*fault*/) noexcept
{
    return table().guard([&] {
        std::string columns;
        for (const column &each : table().columns())
            // With `text`, SQLite makes a text of a constant and asks the collation.
            std::format_to(std::back_inserter(columns), "{} text collate {}, ", name_in_sql(each.name()),
                           each.collation());
        // A table needs a column, and nobody can name this one: SQLite reads no empty name.
        const std::string whole = std::format("create table r({}\"\")", columns);
        if (sqlite3_declare_vtab(database, whole.c_str()) != SQLITE_OK)
            throw std::invalid_argument{
                std::format("the fields cannot be columns: {}", sqlite3_errmsg(database))};
        *made = table().for_sqlite();
    });
}

constexpr sqlite3_module module_of_the_stream = [] {
    sqlite3_module made{};
    made.xConnect = connect;
    made.xDisconnect = [](sqlite3_vtab *) noexcept { return SQLITE_OK; };
    made.xBestIndex = [](sqlite3_vtab *, sqlite3_index_info *) noexcept { return SQLITE_OK; };
    made.xOpen = [](sqlite3_vtab *, sqlite3_vtab_cursor **opened) noexcept {
        *opened = table().cursor();
        return SQLITE_OK;
    };
    made.xClose = [](sqlite3_vtab_cursor *) noexcept { return SQLITE_OK; };
    made.xFilter = [](sqlite3_vtab_cursor *, int, const char *, int, sqlite3_value **) noexcept {
        return table().guard([] { table().start(); });
    };
    made.xNext = [](sqlite3_vtab_cursor *) noexcept {
        // A comparison cannot say that it failed, so the next step does.
        return table().has_a_fault() ? SQLITE_ERROR : table().guard([] { table().next(); });
    };
    made.xEof = [](sqlite3_vtab_cursor *) noexcept { return table().item() ? 0 : 1; };
    made.xColumn = [](sqlite3_vtab_cursor *, sqlite3_context *destination, int place) noexcept {
        return table().guard([&] {
            const std::size_t wanted = std::bit_cast<unsigned>(place);
            if (wanted == table().columns().size())
                throw std::invalid_argument{"the condition has a name with no character"};
            give(destination, table().columns().at(wanted));
        });
    };
    made.xRowid = [](sqlite3_vtab_cursor *, sqlite3_int64 *number) noexcept {
        *number = 0;
        return SQLITE_OK;
    };
    return made;
}();

template <auto Close> struct closed_by {
    template <class T> void operator()(T *held) const noexcept { Close(held); }
};
using database = std::unique_ptr<sqlite3, closed_by<sqlite3_close>>;
using statement = std::unique_ptr<sqlite3_stmt, closed_by<sqlite3_finalize>>;

void expect_ok(const database &open, int result)
{
    table().throw_the_fault();
    if (result != SQLITE_OK)
        throw std::invalid_argument{std::format("SQLite does not take it: {}", sqlite3_errmsg(open.get()))};
}

template <std::size_t... Which> void add_the_searches(const database &open, std::index_sequence<Which...>)
{
    constexpr int flags = SQLITE_UTF8 | SQLITE_DETERMINISTIC | SQLITE_RESULT_SUBTYPE;
    (expect_ok(open, sqlite3_create_function(open.get(), searches.at(Which).name, 1, flags, nullptr,
                                             search_in_a_text<Which>, nullptr, nullptr)),
     ...);
}

database opened()
{
    sqlite3 *made = nullptr;
    const int result = sqlite3_open(":memory:", &made);
    database open{made};
    expect_ok(open, result);
    // A name in double quotes that is unknown is never a text, or a typing mistake would be one.
    for (const int option : {SQLITE_DBCONFIG_DQS_DML, SQLITE_DBCONFIG_DQS_DDL})
        // SQLite has no other function for it. NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
        expect_ok(open, sqlite3_db_config(made, option, 0, nullptr));
    constexpr auto off = std::to_array({SQLITE_DBCONFIG_ENABLE_LOAD_EXTENSION, SQLITE_DBCONFIG_TRUSTED_SCHEMA,
                                        SQLITE_DBCONFIG_ENABLE_FTS3_TOKENIZER, SQLITE_DBCONFIG_ENABLE_TRIGGER,
                                        SQLITE_DBCONFIG_ENABLE_VIEW});
    for (const int option : off)
        // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
        expect_ok(open, sqlite3_db_config(made, option, 0, nullptr));
    // NOLINTNEXTLINE(cppcoreguidelines-pro-type-vararg)
    expect_ok(open, sqlite3_db_config(made, SQLITE_DBCONFIG_DEFENSIVE, 1, nullptr));
    // Bytes in the diagnostic notation have two characters for each byte, and a control character has six.
    constexpr int greatest_size = 8 * 1024 * 1024;
    constexpr sqlite3_int64 greatest_memory = sqlite3_int64{8} * greatest_size;
    sqlite3_hard_heap_limit64(greatest_memory);
    sqlite3_limit(made, SQLITE_LIMIT_LENGTH, greatest_size);
    sqlite3_limit(made, SQLITE_LIMIT_ATTACHED, 0);
    sqlite3_limit(made, SQLITE_LIMIT_WORKER_THREADS, 0);
    add_the_searches(open, std::make_index_sequence<searches.size()>{});
    // The second one is `like` with `escape`, which would otherwise be the one of SQLite.
    for (const int count : {2, 3})
        expect_ok(open, sqlite3_create_function(made, "like", count,
                                                SQLITE_UTF8 | SQLITE_DETERMINISTIC | SQLITE_SUBTYPE, nullptr,
                                                like, nullptr, nullptr));
    // A sort never writes a file, which could hold a secret.
    expect_ok(open, sqlite3_exec(made, "pragma temp_store = memory", nullptr, nullptr, nullptr));
    expect_ok(open, sqlite3_set_authorizer(made, allow, nullptr));
    return open;
}

/// Prepares the text, and makes a column of each name that SQLite does not know.
statement prepared(const database &open, const std::string &text)
{
    constexpr std::string_view unknown = "no such column: ";
    while (true) {
        sqlite3_stmt *made = nullptr;
        const char *rest = nullptr;
        const int result = sqlite3_prepare_v2(open.get(), text.c_str(), -1, &made, &rest);
        statement ready{made};
        const std::string_view fault = sqlite3_errmsg(open.get());
        if (result == SQLITE_OK || table().has_a_fault() || !fault.starts_with(unknown)) {
            expect_ok(open, result);
            if (!std::string_view{rest}.empty())
                throw std::invalid_argument{"where takes one condition of SQL"};
            return ready;
        }
        std::string name{fault.substr(unknown.size())};
        if (std::ranges::contains(table().columns(), name, &column::name))
            throw std::invalid_argument{std::format("write the path {} in double quotes", name_in_sql(name))};
        column &added = table().add(std::move(name));
        expect_ok(open, sqlite3_create_collation(open.get(), added.collation().c_str(), SQLITE_UTF8, &added,
                                                 compare));
        // The table with the old columns goes with the old module.
        expect_ok(open, sqlite3_create_module(open.get(), "r", &module_of_the_stream, nullptr));
    }
}

/// The starts of the text that end with a bracket or a quote, the shortest one first.
auto starts_that_can_be_a_value(std::string_view text)
{
    return std::views::iota(std::size_t{1}, text.size() + 1) |
           std::views::transform([text](std::size_t size) { return text.substr(0, size); }) |
           std::views::filter(
               [](std::string_view start) { return std::string_view{"'])}"}.contains(start.back()); });
}

/// What the scan of a condition gives.
struct scanned_condition {
    /// The condition with a `?` in the place of each value in the diagnostic notation.
    std::string text;
    /// The names and the other words, also those in double quotes.
    std::vector<std::string> words;
    /// The commands of `run`. SQL has a name with the place in this list for each, because SQLite takes
    /// `ls /A` and `ls /a` as one name.
    std::vector<std::string> commands;
    /// The lists of the input that stand as a table, for the same reason.
    std::vector<std::string> lists;
    /// Outside of every bracket: whether a `from` stands there, and where the first word behind its place
    /// does.
    bool has_a_from = false;
    /// A field of the answer can come from two places. A name in double quotes does not count.
    bool has_several_selects = false;
    std::optional<std::size_t> behind_the_from = std::nullopt;
};

std::string name_of_a_command(std::ptrdiff_t place)
{
    return std::format("command {}", place);
}

std::string name_of_a_list(std::ptrdiff_t place)
{
    return std::format("list {}", place);
}
/// What `name_of` gives for the place of it has the name. It is null where nothing has it.
const std::string *with_the_name(const std::vector<std::string> &all, std::string_view name,
                                 std::string (*name_of)(std::ptrdiff_t))
{
    for (const auto &[place, each] : all | std::views::enumerate)
        if (name_of(place) == name)
            return &each;
    return nullptr;
}

/// Takes the name of a table that is a list of the input: `a.b`, `a.b[0].c`, or one in double quotes, `"a.b-c"`.
std::optional<std::string> take_the_list(std::string_view &rest)
{
    std::string_view behind = rest;
    std::optional<std::string> name;
    if (rest.starts_with('"')) {
        name = take_the_quoted(behind);
    } else {
        const auto ends_it = [](char each) {
            return !std::isalnum(each, std::locale::classic()) && !std::string_view{"_.[]"}.contains(each) &&
                   std::bit_cast<signed char>(each) >= 0;
        };
        const auto end = std::ranges::find_if(rest, ends_it);
        name.emplace(rest.begin(), end);
        behind = {end, rest.end()};
    }
    if (!name || !names_a_list(*name))
        return std::nullopt;
    rest = behind;
    return name;
}

/// Follows the statement to the places where a table stands: behind `from` and `join`, and behind a comma between two
/// tables. Each bracket has its own.
class places_of_tables
{
  public:
    [[nodiscard]] bool is_here() const noexcept { return is_here_; }
    void pass_a_word(std::string_view word)
    {
        const auto is_it = [word](std::string_view each) { return is_the_word(word, each); };
        constexpr auto ends = std::to_array<std::string_view>(
            {"select", "where", "group", "having", "window", "order", "limit", "union", "intersect", "except"});
        is_here_ = is_it("from") || is_it("join");
        if (is_it("from"))
            stand_in_this_bracket_.back() = true;
        else if (std::ranges::any_of(ends, is_it))
            stand_in_this_bracket_.back() = false;
    }
    void pass_a_sign(char sign)
    {
        if (sign == '(')
            stand_in_this_bracket_.push_back(is_here_);
        else if (sign == ')' && stand_in_this_bracket_.size() > 1)
            stand_in_this_bracket_.pop_back();
        if (sign == ',')
            is_here_ = stand_in_this_bracket_.back();
        else if (sign != '(' && !std::isspace(sign, std::locale::classic()))
            is_here_ = false;
    }

  private:
    std::vector<bool> stand_in_this_bracket_{false};
    bool is_here_ = false;
};

/// Takes `(ps)` or `('git log -n 20')`, which stands behind `run`, and gives the command.
std::string take_the_command(std::string_view &rest)
{
    const auto refuse = [] {
        throw std::invalid_argument{"run takes a command that stands in the statement: run(ps), or "
                                    "run('git log -n 20')"};
    };
    rest.remove_prefix(1);
    skip_blanks(rest);
    std::string command;
    if (rest.starts_with('\'')) {
        std::optional<std::string> quoted = take_the_quoted(rest);
        if (!quoted)
            refuse();
        command = held_in(std::move(quoted));
        skip_blanks(rest);
    } else {
        const std::string_view plain = rest.substr(0, rest.find(')'));
        command = plain;
        rest.remove_prefix(plain.size());
    }
    if (!rest.starts_with(')'))
        refuse();
    rest.remove_prefix(1);
    return command;
}

/// Takes the values in the diagnostic notation out of the condition. SQL is stepped over here
/// and read by SQLite. A value starts with what is no SQL: a quote directly behind a word, `[`, `{`, and `(`
/// directly behind a number. The library says whether the text up to a bracket or a quote is one item.
scanned_condition scan(std::string_view rest, constants_in_edn &constants)
{
    const auto is_of_a_word = [](char each) {
        return std::isalnum(each, std::locale::classic()) || each == '_' ||
               std::bit_cast<signed char>(each) < 0;
    };
    scanned_condition made;
    int open_brackets = 0;
    const auto look_for_the_from = [&](std::string_view word) {
        constexpr auto behind =
            std::to_array<std::string_view>({"where", "group", "having", "window", "order", "limit"});
        if (open_brackets != 0)
            return;
        if (is_the_word(word, "from"))
            made.has_a_from = true;
        else if (!made.behind_the_from && std::ranges::any_of(behind, [word](std::string_view each) {
                     return is_the_word(word, each);
                 }))
            made.behind_the_from = made.text.size();
    };
    const auto pass = [&](std::size_t count) {
        made.text += rest.substr(0, count);
        rest = rest.substr(std::ranges::min(count, rest.size()));
    };
    const auto pass_up_to = [&](std::string_view start, std::string_view end) {
        pass(start.size());
        const std::size_t place = rest.find(end);
        // SQLite says what is wrong with a text or a comment that has no end.
        pass(place);
        if (place != std::string_view::npos)
            pass(end.size());
    };
    // Each try reads the text from its start again.
    constexpr std::size_t greatest_count_of_tries = 4096;
    auto take_a_value = [&, tries = std::size_t{0}] mutable {
        for (const std::string_view up_to : starts_that_can_be_a_value(rest)) {
            if (++tries > greatest_count_of_tries)
                throw std::invalid_argument{"the SQL has too many quotes and brackets in values of EDN"};
            if (std::optional<owned_value> item = value_from_edn(up_to)) {
                constants.add(std::move(*item));
                made.text += " ? ";
                rest.remove_prefix(up_to.size());
                return true;
            }
        }
        return false;
    };
    places_of_tables tables;
    while (!rest.empty()) {
        const char first = rest.front();
        if (tables.is_here() && (first == '"' || is_of_a_word(first))) {
            if (std::optional<std::string> list = take_the_list(rest)) {
                const auto known = std::ranges::find(made.lists, *list);
                made.text += name_in_sql(name_of_a_list(std::ranges::distance(made.lists.begin(), known)));
                if (known == made.lists.end())
                    made.lists.push_back(*std::move(list));
                tables.pass_a_sign('"');
                continue;
            }
        }
        if (first == '\'' || first == '"' || first == '`') {
            const std::string_view quote = rest.substr(0, 1);
            if (first != '\'')
                made.words.emplace_back(rest.substr(1, rest.find(first, 1) - 1));
            pass_up_to(quote, quote);
            tables.pass_a_sign(first);
        } else if (rest.starts_with("--")) {
            pass_up_to("--", "\n");
        } else if (rest.starts_with("/*")) {
            pass_up_to("/*", "*/");
        } else if (first == '[' || first == '{') {
            if (!take_a_value())
                throw std::invalid_argument{std::format("{:?} starts with no value of EDN", rest)};
        } else if (is_of_a_word(first)) {
            const auto end = std::ranges::find_if_not(rest, is_of_a_word);
            const std::string_view word{rest.begin(), end};
            const std::string_view behind{end, rest.end()};
            tables.pass_a_word(word);
            const bool is_a_number = std::ranges::all_of(
                word, [](char each) { return std::isdigit(each, std::locale::classic()); });
            if (word == "run" && behind.starts_with('(')) {
                rest.remove_prefix(word.size());
                const std::vector<std::string> parts = words_of_an_allowed_command(take_the_command(rest));
                const std::string clean = text_of_a_command(parts);
                const auto known = std::ranges::find(made.commands, clean);
                const auto place = std::ranges::distance(made.commands.begin(), known);
                // One word can be the name of the table as well.
                made.text += parts.size() == 1 ? clean : name_in_sql(name_of_a_command(place));
                if (known == made.commands.end())
                    made.commands.push_back(clean);
                continue;
            }
            // SQLite compares its own bytes with no text and asks nobody, so they are never equal to a field.
            if ((word == "x" || word == "X") && behind.starts_with('\''))
                throw std::invalid_argument{"write bytes as h'ff', and not as x'ff'"};
            // `like'a%'` is SQL, and the library knows no value that starts so.
            if (!(behind.starts_with(is_a_number ? '(' : '\'') && take_a_value())) {
                made.words.emplace_back(word);
                look_for_the_from(word);
                constexpr auto several = std::to_array<std::string_view>({"union", "intersect", "except"});
                made.has_several_selects = made.has_several_selects ||
                                           std::ranges::any_of(several, [word](std::string_view each) { return is_the_word(word, each); });
                pass(word.size());
            }
        } else if (first == ':' && rest.size() > 1 && is_of_a_word(rest.at(1))) {
            const std::string_view name = rest.substr(1);
            const std::string_view behind{std::ranges::find_if_not(name, is_of_a_word), name.end()};
            // SQLite reads :a(b), :a::b and :a$b as one name.
            if (!behind.empty() && std::string_view{"(:$"}.contains(behind.front()))
                throw std::invalid_argument{std::format("the name of a parameter ends before {:?}", behind)};
            pass(rest.size() - behind.size());
        } else if (std::string_view{"?:@$#"}.contains(first)) {
            throw std::invalid_argument{std::format(
                "SQL in one text holds its values itself, and not {}. With no text around it, a value is a word of its own: "
                "user EQ root",
                rest)};
        } else {
            if (first == '(')
                ++open_brackets;
            else if (first == ')')
                --open_brackets;
            tables.pass_a_sign(first);
            pass(1);
        }
    }
    return made;
}

/// Looks at what SQLite makes of the condition (EXPLAIN), for what it would do without a word: only a
/// comparison with a field and `like` know what a value in the diagnostic notation is. Such a value has to go
/// into one of them directly, and what is not known here is refused.
void refuse_what_would_be_false_without_a_word(const statement &program)
{
    enum class place : std::uint8_t { operation = 1, first, second, third, fourth, fifth };
    const auto number = [&](place which) {
        return sqlite3_column_int(program.get(), std::to_underlying(which));
    };
    const auto text = [&](place which) {
        const int column = std::to_underlying(which);
        const void *const held = sqlite3_column_blob(program.get(), column);
        return text_at(held, sqlite3_column_bytes(program.get(), column));
    };
    // SQLITE_AFF_MASK and SQLITE_AFF_TEXT of its source.
    constexpr unsigned affinity_of_a_comparison = 0x47;
    constexpr unsigned affinity_text = 0x42;
    constexpr auto comparisons = std::to_array<std::string_view>({"Eq", "Ne", "Lt", "Le", "Gt", "Ge"});
    std::set<int> of_values;
    std::set<int> known;
    std::set<int> unknown;
    std::set<int> of_lists;
    bool every_list_is_typed = true;
    while (sqlite3_step(program.get()) == SQLITE_ROW) {
        const std::string_view operation = text(place::operation);
        if (operation == "Variable" && sqlite3_bind_parameter_name(program.get(), number(place::first)) == nullptr)
            of_values.insert(number(place::second));
        else if (std::ranges::contains(comparisons, operation))
            // SQLite makes a text of a number only for the field itself, and not for +size.
            (text(place::fourth).starts_with("typed") && (std::bit_cast<unsigned>(number(place::fifth)) &
                                                          affinity_of_a_comparison) == affinity_text
                 ? known
                 : unknown)
                .insert({number(place::first), number(place::third)});
        else if (operation == "OpenEphemeral")
            every_list_is_typed = every_list_is_typed && text(place::fourth).starts_with("k(1,typed");
        else if (operation == "MakeRecord")
            of_lists.insert(number(place::first));
        else if (operation.ends_with("Func") || operation == "Function")
            // The pattern is the first one, and the value the next one.
            (text(place::fourth).starts_with("like(") ? known : unknown).insert(number(place::second));
    }
    (every_list_is_typed ? known : unknown).insert_range(of_lists);
    for (const int each : of_values)
        if (!known.contains(each) || unknown.contains(each))
            throw std::invalid_argument{"a value in EDN stands directly beside a field, as in ip = "
                                        "IP'192.0.2.1', and not in a function"};
}

/// The text for each parameter of the statement, in the order of SQLite. One with a name takes the value of that name,
/// and one without takes the next constant in EDN.
std::vector<std::string> texts_to_bind(const statement &whole, std::span<const std::string> constants,
                                       std::span<const parameter> parameters)
{
    std::vector<std::string> made;
    std::set<std::string_view> used;
    for (const int place : std::views::iota(1, sqlite3_bind_parameter_count(whole.get()) + 1)) {
        const char *const name = sqlite3_bind_parameter_name(whole.get(), place);
        if (name == nullptr) {
            if (constants.empty())
                throw std::logic_error{"a value of the SQL was lost"};
            made.push_back(constants.front());
            constants = constants.subspan(1);
            continue;
        }
        const auto found = std::ranges::find(parameters, std::string_view{name}, &parameter::name);
        // The shell of SQLite takes NULL for it, and then nothing fits.
        if (found == parameters.end())
            throw std::invalid_argument{std::format(
                "SQL in one text holds its values itself, and not {}. With no text around it, a value is a word of its "
                "own: user EQ root",
                name)};
        used.insert(found->name);
        made.emplace_back(found->value);
    }
    if (!constants.empty())
        throw std::logic_error{"a value of the SQL was lost"};
    for (const parameter &each : parameters)
        if (!used.contains(each.name))
            throw std::invalid_argument{std::format("the SQL has no parameter {}", each.name)};
    return made;
}

void bind_the_texts(const database &open, const statement &whole, std::span<const std::string> texts)
{
    for (const auto &[place, text] : std::views::zip(std::views::iota(1), texts))
        expect_ok(open, sqlite3_bind_text64(whole.get(), place, text.data(), text.size(), release_nothing,
                                            SQLITE_UTF8));
}

void give_a_stored_value(sqlite3_context *destination, const stored_column &from, const value &held)
{
    if (from.kind() == column_kind::mixed)
        throw std::invalid_argument{
            std::format("the kind of {:?} is not the same in every record", from.name())};
    const auto give_the_text = [&] {
        const std::string text = text_for_sqlite(held);
        sqlite3_result_text64(destination, text.data(), text.size(), SQLITE_TRANSIENT, SQLITE_UTF8);
    };
    std::visit(
        [&]<class T>(const T &one) {
            if constexpr (whole_number<T>) {
                // A greater one is a text, which is greater than every number for SQLite too.
                if (std::in_range<sqlite3_int64>(one))
                    sqlite3_result_int64(destination, sqlite3_int64{std::bit_cast<std::int64_t>(one)});
                else
                    give_the_text();
            } else if constexpr (std::same_as<T, bool>) {
                sqlite3_result_int(destination, one ? 1 : 0);
            } else if constexpr (std::same_as<T, double>) {
                sqlite3_result_double(destination, one);
            } else {
                give_the_text();
            }
        },
        held);
    if (from.kind() == column_kind::address)
        sqlite3_result_subtype(destination, number_of_an_address);
    else if (from.kind() != column_kind::text)
        sqlite3_result_subtype(destination, number_of_no_text);
}

constexpr sqlite3_module module_of_a_source = [] {
    sqlite3_module made{};
    made.xConnect = [](sqlite3 *in, void *which, int, const char *const *, sqlite3_vtab **connected,
                       char **) noexcept {
        return table().guard([&] {
            source &from = with_the_address(sources().all, [](source &each) { return &each; }, which);
            std::string columns;
            for (const stored_column &each : from.columns())
                std::format_to(std::back_inserter(columns), "{}{}", columns.empty() ? "" : ", ",
                               each.declaration());
            // A table needs a column. This one has no name and no value, so it never stands in an answer.
            if (columns.empty())
                columns = R"("")";
            if (sqlite3_declare_vtab(in, std::format("create table s({})", columns).c_str()) != SQLITE_OK)
                throw std::invalid_argument{std::format("the fields of {} cannot be columns: {}",
                                                        from.command(), sqlite3_errmsg(in))};
            *connected = from.for_sqlite();
        });
    };
    made.xDisconnect = [](sqlite3_vtab *) noexcept { return SQLITE_OK; };
    made.xBestIndex = [](sqlite3_vtab *which, sqlite3_index_info *plan) noexcept {
        return table().guard([&] {
            const source &from = with_the_address(sources().all, &source::for_sqlite, which);
            const std::size_t rows = from.items().size();
            plan->estimatedRows = std::bit_cast<sqlite3_int64>(std::uint64_t{rows});
            plan->estimatedCost = std::ranges::max(1.0, std::stod(std::format("{}", rows)));
            const std::span constraints{plan->aConstraint, std::bit_cast<unsigned>(plan->nConstraint)};
            const std::span usages{plan->aConstraintUsage, constraints.size()};
            for (const auto &[place, each, usage] :
                 std::views::zip(std::views::iota(0), constraints, usages)) {
                if (each.usable == 0 || each.op != SQLITE_INDEX_CONSTRAINT_EQ || each.iColumn < 0 ||
                    from.columns().empty() || sqlite3_vtab_in(plan, place, -1) != 0)
                    continue;
                const stored_column &searched = from.columns().at(std::bit_cast<unsigned>(each.iColumn));
                if (!searched.can_have_an_index() ||
                    sqlite3_vtab_collation(plan, place) != searched.collation_of_the_index())
                    continue;
                // SQLite still compares what comes (`omit` stays 0). Without this plan it would search the
                // whole table for each row of the other one.
                usage.argvIndex = 1;
                plan->idxNum = each.iColumn;
                constexpr double cost_of_a_search = 2;
                plan->estimatedCost = cost_of_a_search;
                plan->estimatedRows = 1;
                break;
            }
        });
    };
    made.xOpen = [](sqlite3_vtab *which, sqlite3_vtab_cursor **opened) noexcept {
        return table().guard([&] {
            source &from = with_the_address(sources().all, &source::for_sqlite, which);
            *opened = &sources().places.emplace_back(place_in_a_source{.from = &from}).for_sqlite;
        });
    };
    made.xClose = [](sqlite3_vtab_cursor *cursor) noexcept {
        return table().guard([&] {
            std::erase_if(sources().places,
                          [cursor](const place_in_a_source &each) { return &each.for_sqlite == cursor; });
        });
    };
    made.xFilter = [](sqlite3_vtab_cursor *cursor, int column, const char *, int count,
                      sqlite3_value **given) noexcept {
        return table().guard([&] {
            place_in_a_source &now = place_of(cursor);
            now.index = nullptr;
            if (count == 0)
                now.go_to(0);
            else
                now.search(std::bit_cast<unsigned>(column), *given);
        });
    };
    made.xNext = [](sqlite3_vtab_cursor *cursor) noexcept {
        // A comparison cannot say that it failed, so the next step does.
        if (table().has_a_fault())
            return SQLITE_ERROR;
        return table().guard([&] { place_of(cursor).go_on(); });
    };
    made.xEof = [](sqlite3_vtab_cursor *cursor) noexcept {
        bool is_at_the_end = true;
        table().guard([&] {
            const place_in_a_source &now = place_of(cursor);
            is_at_the_end = now.row >= now.from->items().size();
        });
        return is_at_the_end ? 1 : 0;
    };
    made.xColumn = [](sqlite3_vtab_cursor *cursor, sqlite3_context *destination, int wanted) noexcept {
        return table().guard([&] {
            const place_in_a_source &now = place_of(cursor);
            if (now.from->columns().empty())
                return;
            const stored_column &from = now.from->columns().at(std::bit_cast<unsigned>(wanted));
            if (const std::optional<owned_value> held = from.value_in(now.from->items().at(now.row)))
                give_a_stored_value(destination, from, held->held);
        });
    };
    // A right join asks for the number of a row, to know the rows that had no partner. SQL cannot name it.
    made.xRowid = [](sqlite3_vtab_cursor *cursor, sqlite3_int64 *number) noexcept {
        return table().guard(
            [&] { *number = std::bit_cast<sqlite3_int64>(std::uint64_t{place_of(cursor).row}); });
    };
    return made;
}();

/// Compares two texts by what they mean. One that is no such value is an error and never just unequal.
template <auto Read>
int compare_the_meaning(void *, int size_of_left, const void *left, int size_of_right,
                        const void *right) noexcept
{
    std::strong_ordering order = std::strong_ordering::equal;
    table().guard([&] {
        const std::string_view one = text_at(left, size_of_left);
        const std::string_view other = text_at(right, size_of_right);
        if (one != other)
            order = order_in_sql(Read(one), Read(other));
    });
    if (order == std::strong_ordering::equal)
        return 0;
    return order == std::strong_ordering::less ? -1 : 1;
}
/// `nan` and `inf` are numbers for the library and texts for SQLite, which are above every number.
bool is_a_number_in_sql(std::string_view text)
{
    const std::optional<double> number = number_from<double>(text);
    return number && std::isfinite(*number);
}

/// The result of a function is a plain text for SQLite. `max(modified) > '2026-12-17T05:00:00Z'` would
/// compare letters, and so would an address that is written in another way than the tools write it.
void refuse_a_meaning_beside_an_expression(std::string_view text)
{
    if (text.contains('T') && whole_text_as<cbor::date_time>(text))
        throw std::invalid_argument{std::format(
            "the time {:?} stands beside an expression: write collate typed_time behind the expression",
            text)};
    if (const std::optional<cbor::ip_address> address = whole_text_as<cbor::ip_address>(text))
        if (const std::string usual = text_of_an_item(*address); usual != text)
            throw std::invalid_argument{std::format("write the address {:?} as {}", text, usual)};
}

/// SQLite puts every text above every number, so `resident > 'big'` would be false for each record. The
/// program for the statement (EXPLAIN) shows such a constant, and it is an error.
void refuse_texts_beside_numbers(const statement &program, const std::vector<std::string> &bound)
{
    enum class place : std::uint8_t { operation = 1, first, second, third, fourth, fifth };
    const auto number = [&](place which) {
        return sqlite3_column_int(program.get(), std::to_underlying(which));
    };
    const auto text = [&](place which) {
        const int column = std::to_underlying(which);
        const void *const held = sqlite3_column_blob(program.get(), column);
        return std::string{text_at(held, sqlite3_column_bytes(program.get(), column))};
    };
    // SQLITE_AFF_MASK, and SQLITE_AFF_NUMERIC up to SQLITE_AFF_REAL of its source.
    constexpr unsigned affinity_of_a_comparison = 0x47;
    constexpr unsigned affinity_text = 'B';
    const auto is_for_numbers = [](std::integral auto affinity) {
        return affinity >= 'C' && affinity <= 'E';
    };
    constexpr auto comparisons = std::to_array<std::string_view>({"Eq", "Ne", "Lt", "Le", "Gt", "Ge"});
    // The places that these write into. SQLite uses a place again, and then the text in it is gone. One that
    // is not known here leads to an error too many, and never to one too few.
    constexpr auto write_into_the_third = std::to_array<std::string_view>(
        {"Column", "VColumn", "Concat", "Function", "PureFunc", "Add", "Subtract", "Multiply", "Divide",
         "Remainder", "And", "Or", "BitAnd", "BitOr", "ShiftLeft", "ShiftRight"});
    constexpr auto write_into_the_second = std::to_array<std::string_view>(
        {"Integer", "Real", "Null", "Copy", "SCopy", "Rowid", "Not", "BitNot", "IsTrue"});
    struct text_of_the_statement {
        int at;
        std::string held;
        bool is_from_an_argument;
        int gone;
    };
    struct use {
        int at;
        int step;
    };
    std::vector<text_of_the_statement> texts;
    std::vector<use> beside_numbers;
    std::vector<use> beside_an_expression;
    int step = 0;
    const auto remove = [&](int at) {
        for (text_of_the_statement &each : texts)
            if (each.at == at)
                each.gone = std::ranges::min(each.gone, step);
    };
    const auto add = [&](std::string held, bool is_from_an_argument) {
        const int at = number(place::second);
        remove(at);
        texts.push_back({at, std::move(held), is_from_an_argument, std::numeric_limits<int>::max()});
    };
    for (; sqlite3_step(program.get()) == SQLITE_ROW; ++step) {
        const std::string operation = text(place::operation);
        if (operation == "String8")
            add(text(place::fourth), false);
        else if (operation == "Variable")
            add(bound.at(std::bit_cast<unsigned>(number(place::first)) - 1U), true);
        else if (operation == "Cast")
            remove(number(place::first));
        else if (std::ranges::contains(write_into_the_third, operation))
            remove(number(place::third));
        else if (std::ranges::contains(write_into_the_second, operation))
            remove(number(place::second));
        else if (std::ranges::contains(comparisons, operation)) {
            const unsigned affinity =
                std::bit_cast<unsigned>(number(place::fifth)) & affinity_of_a_comparison;
            const bool has_a_meaning = affinity == affinity_text || text(place::fourth).starts_with("typed");
            for (const int at : {number(place::first), number(place::third)})
                if (is_for_numbers(affinity))
                    beside_numbers.push_back({at, step});
                else if (!has_a_meaning)
                    beside_an_expression.push_back({at, step});
        } else if (operation == "MakeRecord" || operation == "Affinity")
            for (const auto &[at, affinity] :
                 std::views::zip(std::views::iota(number(place::first)), text(place::fourth)))
                if (is_for_numbers(affinity))
                    beside_numbers.push_back({at, step});
    }
    const auto stands_in = [](const std::vector<use> &uses, const text_of_the_statement &wanted) {
        return std::ranges::any_of(
            uses, [&wanted](const use &each) { return each.at == wanted.at && each.step <= wanted.gone; });
    };
    for (const text_of_the_statement &each : texts) {
        // `length(name) > ?` compares a number with a text, and SQLite says nothing about it.
        if (stands_in(beside_an_expression, each)) {
            refuse_a_meaning_beside_an_expression(each.held);
            if (each.is_from_an_argument && number_from<double>(each.held))
                throw std::invalid_argument{std::format(
                    "{:?} stands beside an expression: write cast(? as integer), or cast(? as text)",
                    each.held)};
        }
        if (stands_in(beside_numbers, each) && !is_a_number_in_sql(each.held))
            throw std::invalid_argument{std::format("{:?} stands beside a number and is none", each.held)};
    }
}

/// Prepares the statement. It starts the tool of each table that SQLite does not know yet, and makes a column
/// of each path into a record.
statement prepared_with_its_sources(const database &open, const std::string &text,
                                    const scanned_condition &in_sql)
{
    constexpr std::string_view no_table = "no such table: ";
    constexpr std::string_view no_column = "no such column: ";
    const auto declare = [&open](source &each) {
        expect_ok(open, sqlite3_create_module(open.get(), each.table().c_str(), &module_of_a_source, &each));
    };
    while (true) {
        sqlite3_stmt *made = nullptr;
        const char *rest = nullptr;
        const int result = sqlite3_prepare_v2(open.get(), text.c_str(), -1, &made, &rest);
        statement ready{made};
        const std::string fault = sqlite3_errmsg(open.get());
        if (result == SQLITE_OK) {
            expect_ok(open, result);
            if (!std::string_view{rest}.empty())
                throw std::invalid_argument{"tuql takes one statement, with no ; behind it"};
            return ready;
        }
        if (!table().has_a_fault() && fault.starts_with(no_table)) {
            std::string name = fault.substr(no_table.size());
            if (is_a_source(name))
                expect_ok(open, result);
            if (name == name_of_the_input) {
                declare(sources().all.emplace_back(std::cin, sources().room));
                continue;
            }
            if (const std::string *const list = with_the_name(in_sql.lists, name, name_of_a_list)) {
                if (!is_a_source(name_of_the_input))
                    declare(sources().all.emplace_back(std::cin, sources().room));
                const source &input = *std::ranges::find(sources().all, name_of_the_input, &source::table);
                declare(sources().all.emplace_back(std::move(name), input, *list, sources().room));
                continue;
            }
            const std::string *const command = with_the_name(in_sql.commands, name, name_of_a_command);
            // Two words in a name of a table are no command: `run` says what one is.
            if (name.contains(' ') && command == nullptr)
                throw std::invalid_argument{std::format("{:?} is no table: write run('{}')", name, name)};
            const std::string words = command == nullptr ? name : *command;
            declare(sources().all.emplace_back(std::move(name), words, sources().room));
            continue;
        }
        if (!table().has_a_fault() && fault.starts_with(no_column)) {
            // The name of a table can stand before the path.
            const std::string path = fault.substr(no_column.size());
            const std::string behind_the_table = path.substr(path.find('.') + 1);
            const auto add = [&](source &each) {
                return each.add_the_path(path) || each.add_the_path(behind_the_table);
            };
            const auto changed = std::ranges::find_if(sources().all, add);
            if (changed == sources().all.end())
                throw std::invalid_argument{std::format("no record has the field {:?}", path)};
            declare(*changed);
            continue;
        }
        expect_ok(open, result);
    }
}

/// The value of a row. A field that stands as it is keeps the kind that it had in the record. A text and bytes point
/// into the row, so they are there until the next one comes.
owned_value value_of_the_result(const statement &from, int place, bool has_one_origin)
{
    const int type = sqlite3_column_type(from.get(), place);
    if (type == SQLITE_NULL)
        return {};
    const auto name_at = [](const char *name) { return name == nullptr ? std::string_view{} : name; };
    const auto origin = std::ranges::find(
        sources().all, name_at(sqlite3_column_table_name(from.get(), place)), &source::table);
    const stored_column *column = nullptr;
    if (has_one_origin && origin != sources().all.end()) {
        const auto found = std::ranges::find(
            origin->columns(), name_at(sqlite3_column_origin_name(from.get(), place)), &stored_column::name);
        column = found == origin->columns().end() ? nullptr : &*found;
    }
    const column_kind kind = column == nullptr ? column_kind::none : column->kind();
    if (type == SQLITE_INTEGER) {
        const std::int64_t number = sqlite3_column_int64(from.get(), place);
        if (kind == column_kind::logic)
            return owned_value{value{number != 0}};
        if (std::in_range<std::uint64_t>(number))
            return owned_value{value{std::bit_cast<std::uint64_t>(number)}};
        return owned_value{value{number}};
    }
    if (type == SQLITE_FLOAT)
        return owned_value{value{sqlite3_column_double(from.get(), place)}};
    const void *const held = sqlite3_column_blob(from.get(), place);
    const std::string_view text = text_at(held, sqlite3_column_bytes(from.get(), place));
    const auto as_a_text = [&text] {
        return std::visit([](const auto &one) { return owned_value{value{one}}; }, text_in_utf_8(text));
    };
    if (type == SQLITE_BLOB)
        return owned_value{value{std::as_bytes(std::span{text})}};
    switch (kind) {
    case column_kind::number:
        return owned_value{value{held_in(number_from<std::uint64_t>(text))}};
    case column_kind::time:
        return owned_value{value{held_in(time_from(text))}};
    case column_kind::address:
        return owned_value{value{held_in(whole_text_as<cbor::ip_address>(text))}};
    case column_kind::network:
        return held_in(value_from_edn(std::format("IP'{}'", text)));
    case column_kind::item:
        return held_in(value_from_edn(text));
    case column_kind::text:
        // Names of files are bytes in every record, and one that is UTF-8 stays bytes too.
        if (column->has_a_text())
            return as_a_text();
        return owned_value{value{std::as_bytes(std::span{text})}};
    case column_kind::none:
    case column_kind::logic:
    case column_kind::mixed:
        return as_a_text();
    }
    std::unreachable();
}

} // namespace

void pass_the_records_that_fit(const std::string &condition, std::span<const parameter> parameters,
                               std::istream &input, const std::function<void(std::span<const char>)> &take)
{
    const database open = opened();
    expect_ok(open, sqlite3_create_module(open.get(), "r", &module_of_the_stream, nullptr));
    const scanned_condition in_sql = scan(condition, table().constants());
    // The line ends before the bracket, so that a comment in the condition does not hide it. What leaves the
    // one bracket of the first form, such as `1) order by (size`, breaks in the three of the second one, and
    // what leaves three breaks in the first.
    const statement alone = prepared(open, std::format("select ({}\n) from r", in_sql.text));
    const std::string text = std::format("select 1 from r where ((({}\n)))", in_sql.text);
    const statement whole = prepared(open, text);
    refuse_what_would_be_false_without_a_word(prepared(open, std::format("explain {}", text)));
    const std::vector<std::string> constants(std::from_range, table().constants().words());
    const std::vector<std::string> bound = texts_to_bind(whole, constants, parameters);
    bind_the_texts(open, whole, bound);
    table().look_for_other_spellings(in_sql.words);
    table().read_from(input);
    while (true) {
        const int result = sqlite3_step(whole.get());
        table().throw_the_fault();
        if (result == SQLITE_DONE)
            break;
        if (result != SQLITE_ROW)
            throw std::invalid_argument{std::format("the condition failed: {}", sqlite3_errmsg(open.get()))};
        take(table().record());
    }
    table().throw_where_a_field_never_came();
}

void give_the_answer(const std::string &statement_in_sql, std::span<const parameter> parameters,
                     const std::function<void(std::string_view, std::span<const value>)> &take)
{
    const database open = opened();
    constexpr int flags = SQLITE_UTF8;
    expect_ok(open, sqlite3_create_collation(open.get(), "typed_time", flags, nullptr,
                                             compare_the_meaning<meaning_as_a_time>));
    expect_ok(open, sqlite3_create_collation(open.get(), "typed_address", flags, nullptr,
                                             compare_the_meaning<meaning_as_an_address>));
    scanned_condition in_sql = scan(statement_in_sql, table().constants());
    // Nothing starts for a text that is no question.
    const std::string_view first = in_sql.words.empty() ? std::string_view{} : in_sql.words.front();
    const bool needs_a_select = starts_behind_the_select(first);
    if (!needs_a_select && !starts_with_a_select(first))
        throw std::invalid_argument{"tuql takes a select and nothing else"};
    if (!in_sql.has_a_from)
        in_sql.text.insert(in_sql.behind_the_from.value_or(in_sql.text.size()),
                           std::format("\nfrom {} ", name_of_the_input));
    if (needs_a_select)
        in_sql.text.insert(0, "select * ");

    const statement whole = prepared_with_its_sources(open, in_sql.text, in_sql);
    const int count = sqlite3_column_count(whole.get());
    if (count == 0 || sqlite3_stmt_readonly(whole.get()) == 0 || sqlite3_stmt_isexplain(whole.get()) != 0)
        throw std::invalid_argument{"tuql takes a select and nothing else"};
    const std::vector<std::string> constants(
        std::from_range, table().constants().values() | std::views::transform(text_for_sqlite));
    const std::vector<std::string> bound = texts_to_bind(whole, constants, parameters);
    refuse_texts_beside_numbers(
        prepared_with_its_sources(open, std::format("explain {}", in_sql.text), in_sql), bound);
    bind_the_texts(open, whole, bound);

    // Behind `union`, a field comes from several places, and SQLite names only the first one.
    const bool has_one_origin = !in_sql.has_several_selects;

    std::vector<value> keys;
    for (const int place : std::views::iota(0, count)) {
        const std::string_view key = sqlite3_column_name(whole.get(), place);
        if (std::ranges::any_of(keys, [&key](const value &known) { return are_equal(known, key); }) && !key.empty())
            throw std::invalid_argument{std::format(
                "two fields of the answer have the name {:?}: give one another name with as", key)};
        keys.emplace_back(key);
    }
    const std::string shape = text_of_the_shape(keys);
    while (true) {
        const int result = sqlite3_step(whole.get());
        table().throw_the_fault();
        if (result == SQLITE_DONE)
            break;
        if (result != SQLITE_ROW)
            throw std::invalid_argument{std::format("the statement failed: {}", sqlite3_errmsg(open.get()))};
        // A field with no value is not there, as in every record.
        const std::vector<owned_value> row(
            std::from_range, std::views::iota(0, count) | std::views::transform([&](int place) {
                                 return value_of_the_result(whole, place, has_one_origin);
                             }));
        const std::vector<value> made(std::from_range, row | std::views::transform(&owned_value::held));
        take(shape, made);
    }
    table().throw_where_a_field_never_came();
}

} // namespace typed
