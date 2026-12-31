// The one place that calls SQLite. SQLite reads the condition and joins its parts. The values are compared
// here, by the kinds that CBOR has, because SQLite has only five.
//
// Nothing is stored in SQLite: its table `r` is the stream, and a row is the record that was read last. A
// name in the condition that SQLite does not know becomes a column, which is the field with this name.
#include "sql.hpp"

#include "like.hpp"
#include "stream.hpp"
#include "table.hpp"

#include <sqlite3.h>

#include <deque>
#include <exception>
#include <list>
#include <locale>
#include <map>
#include <memory>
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

/// For a value that is there by the order of the calls.
template <class T> const T &held_in(const std::optional<T> &one)
{
    if (!one)
        throw std::logic_error{"SQLite asked for a value before the record was read"};
    return *one;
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

/// What an item is that has no order of its own.
enum class other_kind : std::uint8_t { address, network, list, map, rest };

other_kind kind_of(const any_item &item)
{
    if (read_as<cbor::ip_address>(item))
        return other_kind::address;
    if (read_as<cbor::ip_network>(item))
        return other_kind::network;
    if (read_as<std::vector<any_item>>(item))
        return other_kind::list;
    return read_as<record>(item) ? other_kind::map : other_kind::rest;
}

bool are_of_one_kind(const value &left, const value &right)
{
    const auto *const one = std::get_if<any_item>(&left);
    const auto *const other = std::get_if<any_item>(&right);
    return family_of(left) == family_of(right) &&
           (one == nullptr || other == nullptr || kind_of(*one) == kind_of(*other));
}

/// An address and a network stand without the notation around it, `IP'192.0.2.1'`, so that `glob` and
/// `substr` see it.
std::string text_of_an_item(const any_item &item)
{
    const std::string text = edn_of(item);
    if (!read_as<cbor::ip_network>(item))
        return text;
    constexpr char quote = '\'';
    return std::string(std::from_range, text |
                                            std::views::drop_while([](char each) { return each != quote; }) |
                                            std::views::drop(1) |
                                            std::views::take_while([](char each) { return each != quote; }));
}

/// The values that the condition writes in the diagnostic notation, such as `IP'192.0.2.5'`. SQLite sees a
/// word for each, and gives it back to a comparison, which finds the value here. No input can hold such a
/// word, because it has a number by chance in it.
class constants_in_edn
{
  public:
    /// The word for the value.
    const std::string &add(std::vector<char> item)
    {
        constant &made = constants_.emplace_back();
        fill(made.item, std::move(item));
        made.held = value_of(*made.item);
        made.word = std::format("EDN {:08x}{:08x} {}", chance_(), chance_(), constants_.size());
        if (const auto *const text = std::get_if<std::string_view>(&made.held))
            made.characters = *text;
        else if (const auto *const some = std::get_if<bytes>(&made.held))
            made.characters.assign_range(
                *some | std::views::transform([](std::byte each) { return std::to_integer<char>(each); }));
        else if (read_as<cbor::ip_network>(*made.item))
            made.characters = text_of_an_item(*made.item);
        return made.word;
    }
    [[nodiscard]] auto words() const { return constants_ | std::views::transform(&constant::word); }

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
                std::format("{} is no value of the type of the field", edn_of(*found->item))};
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
            throw std::invalid_argument{std::format("{} is no pattern for like", edn_of(*found->item))};
        return found->characters;
    }

  private:
    struct constant {
        std::string word;
        owned_item item;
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
    const auto *const one = std::get_if<any_item>(&left);
    const auto *const other = std::get_if<any_item>(&right);
    if (one == nullptr || other == nullptr)
        return order_of(left, right);
    return std::string_view{std::span<const char>{*one}} <=> std::string_view{std::span<const char>{*other}};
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
    const std::optional<value> &value_in(std::span<const char> item)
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
        const value &field = held_in(value_);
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
        owned_item memory;
    };
    static constexpr std::size_t greatest_count_of_constants = 256;

    void read(std::span<const char> item)
    {
        is_read_ = true;
        const std::size_t kind_before = kind_;
        value_ = field_.value_in(item);
        has_come_ = has_come_ || value_.has_value();
        value_ = without_the_secret(value_);
        if (!value_)
            return;
        kind_ = value_->index();
        if (kind_ != kind_before)
            constants_.clear();
        const family now = family_of(*value_);
        if (family_.value_or(now) != now)
            throw std::invalid_argument{
                std::format("the kind of {:?} is not the same in every record", name_)};
        if (was_sorted_as_text_ && now != family::text)
            throw_that_no_list_can_be_read();
        family_ = now;
        std::visit(
            [this]<class T>(const T &held) {
                if constexpr (std::same_as<T, std::string_view>)
                    text_ = held;
                else if constexpr (std::same_as<T, bytes>)
                    text_.assign_range(held | std::views::transform([](std::byte each) {
                                           return std::to_integer<char>(each);
                                       }));
                else if constexpr (std::same_as<T, bool>)
                    // SQLite has no bool. Its `true` is 1.
                    text_ = held ? "1" : "0";
                else if constexpr (std::same_as<T, time_point>)
                    text_ = std::format("{:%FT%TZ}", held);
                else if constexpr (std::same_as<T, any_item>)
                    text_ = text_of_an_item(held);
                else if constexpr (!std::same_as<T, std::nullptr_t>)
                    text_ = std::format("{}", held);
            },
            *value_);
    }

    /// What a secret holds, where it shows it. A hidden one and `undefined` say no value, and that is NULL.
    static std::optional<value> without_the_secret(const std::optional<value> &held)
    {
        using any_secret = cbor::tagged_item<any_item, tag_of_a_secret>;
        const auto *const item = held ? std::get_if<any_item>(&*held) : nullptr;
        if (item == nullptr)
            return held;
        const std::optional<any_secret> one = read_as<any_secret>(*item);
        const any_item shown = one ? one->content : *item;
        return read_as<cbor::undefined_t>(shown) ? std::nullopt : std::optional{value_of(shown)};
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
    field_name field_;
    std::size_t number_;
    bool is_read_ = false;
    bool has_come_ = false;
    std::size_t kind_ = std::variant_npos;
    bool was_sorted_as_text_ = false;
    std::optional<value> value_;
    std::optional<family> family_;
    std::string text_;
    /// The values point into the keys and into the memory beside them, and a map never moves these.
    std::map<std::string, constant, std::less<>> constants_;
};

/// SQLite passes a number of 8 bits beside a value: the number of its column, or this one behind `ip(...)`.
constexpr std::uint8_t number_of_an_address = 255;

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
        if (columns_.size() == number_of_an_address - 1)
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
        if (!had_a_record_)
            return;
        for (const column &each : columns_)
            if (!each.has_come())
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

/// The address as an item in the memory.
any_item item_of(const cbor::ip_address &one, owned_item &memory)
{
    std::vector<char> item;
    cbor::structs::encode(item, one);
    fill(memory, std::move(item));
    return *memory;
}

void give(sqlite3_context *destination, column &from)
{
    const std::optional<value> &held = from.value_in(table().record());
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
        *held);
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
        owned_item found_address;
        const like_pattern &pattern =
            table().pattern(table().constants().characters_of_the_pattern(text_of(both.front())));
        const auto from = std::ranges::find(table().columns(),
                                            std::size_t{sqlite3_value_subtype(both.back())}, &column::number);
        const auto whole = [&]() -> value {
            const std::string_view text = text_of(both.back());
            if (sqlite3_value_subtype(both.back()) == number_of_an_address)
                return item_of(whole_text_as<cbor::ip_address>(text).value(), found_address);
            if (from == table().columns().end())
                return text;
            const value field = held_in(from->value_in(table().record()));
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
    owned_item memory;
    return first_in<cbor::ip_address>(text).transform([&](const cbor::ip_address &one) {
        return found_text{text_of_an_item(item_of(one, memory)), number_of_an_address};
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
constexpr auto functions_that_only_compute = std::to_array<std::string_view>({"abs",
                                                                              "ceil",
                                                                              "ceiling",
                                                                              "char",
                                                                              "clock",
                                                                              "coalesce",
                                                                              "concat",
                                                                              "concat_ws",
                                                                              "current_date",
                                                                              "current_time",
                                                                              "current_timestamp",
                                                                              "date",
                                                                              "datetime",
                                                                              "day",
                                                                              "floor",
                                                                              "format",
                                                                              "glob",
                                                                              "hex",
                                                                              "ifnull",
                                                                              "iif",
                                                                              "instr",
                                                                              "ip",
                                                                              "julianday",
                                                                              "length",
                                                                              "like",
                                                                              "lower",
                                                                              "ltrim",
                                                                              "max",
                                                                              "min",
                                                                              "mod",
                                                                              "nullif",
                                                                              "octet_length",
                                                                              "printf",
                                                                              "replace",
                                                                              "round",
                                                                              "rtrim",
                                                                              "sign",
                                                                              "strftime",
                                                                              "substr",
                                                                              "substring",
                                                                              "time",
                                                                              "timediff",
                                                                              "trim",
                                                                              "typeof",
                                                                              "unhex",
                                                                              "unicode",
                                                                              "unixepoch",
                                                                              "upper"});

/// SQLite asks here for each thing that the condition would do.
int allow(void * /*nothing*/, int action, const char *of, const char *name, const char * /*schema*/,
          const char * /*trigger*/) noexcept
{
    const int result = table().guard([&] {
        const std::string_view first = of == nullptr ? "" : of;
        const std::string_view second = name == nullptr ? "" : name;
        if (action == SQLITE_SELECT)
            return;
        if (action == SQLITE_READ && first == "r") {
            if (second == "ROWID" && !std::ranges::contains(table().columns(), second, &column::name))
                throw std::invalid_argument{"rowid is a name of SQLite, and no field"};
            return;
        }
        if (action == SQLITE_FUNCTION) {
            if (std::ranges::contains(functions_that_only_compute, second))
                return;
            throw std::invalid_argument{std::format("the function {} is not allowed", second)};
        }
        throw std::invalid_argument{"the condition can only read the fields of a record"};
    });
    return result == SQLITE_OK ? SQLITE_OK : SQLITE_DENY;
}

/// A name in double quotes, where a quote stands twice.
std::string name_in_sql(std::string_view name)
{
    std::string made{'"'};
    for (const char each : name)
        made.append(each == '"' ? "\"\"" : std::string_view{&each, 1});
    return made += '"';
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
        throw std::invalid_argument{std::format("the condition is no SQL: {}", sqlite3_errmsg(open.get()))};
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
    expect_ok(open, sqlite3_create_module(made, "r", &module_of_the_stream, nullptr));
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
    /// For each `?`, whether it stands for such a value. Every other one takes an argument.
    std::vector<bool> is_in_edn;
};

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
    const auto take_a_value = [&] {
        for (const std::string_view up_to : starts_that_can_be_a_value(rest))
            if (std::optional<std::vector<char>> item = item_from_edn(up_to)) {
                constants.add(std::move(*item));
                made.text += " ? ";
                made.is_in_edn.push_back(true);
                rest.remove_prefix(up_to.size());
                return true;
            }
        return false;
    };
    while (!rest.empty()) {
        const char first = rest.front();
        if (first == '\'' || first == '"' || first == '`') {
            const std::string_view quote = rest.substr(0, 1);
            if (first != '\'')
                made.words.emplace_back(rest.substr(1, rest.find(first, 1) - 1));
            pass_up_to(quote, quote);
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
            const bool is_a_number = std::ranges::all_of(
                word, [](char each) { return std::isdigit(each, std::locale::classic()); });
            // `like'a%'` is SQL, and the library knows no value that starts so.
            if (!(behind.starts_with(is_a_number ? '(' : '\'') && take_a_value())) {
                made.words.emplace_back(word);
                pass(word.size());
            }
        } else if (first == '?' && (rest.size() == 1 || !is_of_a_word(rest.at(1)))) {
            made.is_in_edn.push_back(false);
            pass(1);
        } else if (std::string_view{"?:@$#"}.contains(first)) {
            throw std::invalid_argument{
                std::format("a value from an argument is one ? and nothing else, not {}", rest)};
        } else {
            pass(1);
        }
    }
    return made;
}

/// Looks at what SQLite makes of the condition (EXPLAIN), for the two things that it would do without a word:
/// `x'ff'` is never equal to a field, because SQLite compares bytes with no text and asks nobody; and only a
/// comparison with a field and `like` know what a value in the diagnostic notation is. Such a value has to go
/// into one of them directly, and what is not known here is refused.
void refuse_what_would_be_false_without_a_word(const statement &program, const std::vector<bool> &is_in_edn)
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
        if (operation == "Blob")
            throw std::invalid_argument{"write bytes as h'ff', and not as x'ff'"};
        if (operation == "Variable" && is_in_edn.at(std::bit_cast<unsigned>(number(place::first)) - 1U))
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

} // namespace

bool takes_arguments(std::string_view condition)
{
    constants_in_edn ignored;
    return condition.contains('?') && !condition.starts_with('$') &&
           std::ranges::contains(scan(condition, ignored).is_in_edn, false);
}

void pass_the_records_that_fit(const std::string &condition, std::span<const std::string_view> arguments,
                               std::istream &input, const std::function<void(std::span<const char>)> &take)
{
    const database open = opened();
    const scanned_condition in_sql = scan(condition, table().constants());
    if (std::cmp_not_equal(std::ranges::count(in_sql.is_in_edn, false), arguments.size()))
        throw std::invalid_argument{std::format("the condition has {} times ?, and {} arguments follow it",
                                                std::ranges::count(in_sql.is_in_edn, false),
                                                arguments.size())};
    // The line ends before the bracket, so that a comment in the condition does not hide it. What leaves the
    // one bracket of the first form, such as `1) order by (size`, breaks in the three of the second one, and
    // what leaves three breaks in the first.
    const statement alone = prepared(open, std::format("select ({}\n) from r", in_sql.text));
    const std::string text = std::format("select 1 from r where ((({}\n)))", in_sql.text);
    const statement whole = prepared(open, text);
    refuse_what_would_be_false_without_a_word(prepared(open, std::format("explain {}", text)),
                                              in_sql.is_in_edn);
    if (std::cmp_not_equal(sqlite3_bind_parameter_count(whole.get()), in_sql.is_in_edn.size()))
        throw std::logic_error{"a value of the condition was lost"};
    const auto words = table().constants().words();
    auto word = words.begin();
    auto argument = arguments.begin();
    for (const auto &[place, is_in_edn] : std::views::zip(std::views::iota(1), in_sql.is_in_edn)) {
        const std::string_view bound = is_in_edn ? std::string_view{*word++} : *argument++;
        expect_ok(open, sqlite3_bind_text64(whole.get(), place, bound.data(), bound.size(), release_nothing,
                                            SQLITE_UTF8));
    }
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

} // namespace typed
