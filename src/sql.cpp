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
#include <map>
#include <memory>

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
    [[nodiscard]] bool has_come() const noexcept { return family_.has_value(); }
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

    void take_the_next_record() noexcept { is_read_ = false; }

    /// Both are texts of this column or of the condition. The kind of the field says what they mean.
    std::strong_ordering order(std::string_view left, std::string_view right)
    {
        if (!value_) {
            // This record has no such field, so these are constants of a list, which SQLite sorts once.
            was_sorted_as_text_ = true;
            return left <=> right;
        }
        if (std::holds_alternative<double>(*value_))
            throw std::invalid_argument{std::format("{:?} is a number with a fraction: compare it with a "
                                                    "number without quotes, and not with a list",
                                                    name_)};
        if (constants_.size() > greatest_count_of_constants)
            constants_.clear();
        const value &field = *value_;
        return order_in_sql(meaning_of(left, field), meaning_of(right, field));
    }

  private:
    struct constant {
        value meaning;
        owned_item memory;
    };
    static constexpr std::size_t greatest_count_of_constants = 256;

    void read(std::span<const char> item)
    {
        is_read_ = true;
        const std::size_t kind_before = value_ ? value_->index() : std::variant_npos;
        value_ = field_.value_in(item);
        if (!value_)
            return;
        if (value_->index() != kind_before)
            constants_.clear();
        const family now = family_of(*value_);
        if (family_.value_or(now) != now)
            throw std::invalid_argument{
                std::format("the kind of {:?} is not the same in every record", name_)};
        if (was_sorted_as_text_ && now != family::text)
            throw std::invalid_argument{std::format(
                "the first record has no {:?}, so a list cannot be read for it: use = and or", name_)};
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
                    text_ = edn_of(held);
                else if constexpr (!std::same_as<T, std::nullptr_t>)
                    text_ = std::format("{}", held);
            },
            *value_);
    }

    value meaning_of(std::string_view text, const value &field)
    {
        if (text == text_)
            return field;
        const auto known = constants_.find(text);
        if (known != constants_.end())
            return known->second.meaning;
        const auto [place, is_new] = constants_.try_emplace(std::string{text});
        constant &made = place->second;
        // An address needs no notation around it: the field says what it is.
        const auto *const item = std::get_if<any_item>(&field);
        if (item != nullptr && read_as<address>(*item))
            if (std::optional<std::vector<char>> one = item_from_edn(std::format("IP'{}'", text))) {
                fill(made.memory, std::move(*one));
                made.meaning = *made.memory;
                return made.meaning;
            }
        try {
            made.meaning = literal_for(field, place->first, made.memory);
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
    bool was_sorted_as_text_ = false;
    std::optional<value> value_;
    std::optional<family> family_;
    std::string text_;
    /// The values point into the keys and into the memory beside them, and a map never moves these.
    std::map<std::string, constant, std::less<>> constants_;
};

/// The table `r`. The program has one, and so no pointer of SQLite is ever cast to one of ours.
class stream_table
{
  public:
    [[nodiscard]] sqlite3_vtab *for_sqlite() noexcept { return &for_sqlite_; }
    [[nodiscard]] sqlite3_vtab_cursor *cursor() noexcept { return &cursor_; }

    void read_from(std::istream &input) { input_.emplace(input); }
    [[nodiscard]] std::span<const char> record() const { return held_in(item_); }

    column &add(std::string name)
    {
        // SQLite passes the number on in 8 bits.
        if (columns_.size() == std::numeric_limits<std::uint8_t>::max())
            throw std::invalid_argument{"the condition names too many fields"};
        column &made = columns_.emplace_back(std::move(name), columns_.size() + 1);
        return made;
    }
    [[nodiscard]] std::deque<column> &columns() noexcept { return columns_; }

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
        if (!item_)
            return;
        // `1 or sise > 5` never asks for the field, and the typing mistake is an error too.
        for (column &each : columns_ | std::views::filter(std::not_fn(&column::has_come)))
            each.value_in(*item_);
    }
    [[nodiscard]] const std::optional<std::span<const char>> &item() const noexcept { return item_; }
    void throw_where_a_field_never_came() const
    {
        if (!had_a_record_)
            return;
        for (const column &each : columns_)
            if (!each.has_come())
                each.field().throw_that_no_record_has_it();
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
    std::list<pattern_with_its_text> patterns_;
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
                    ->order(text_at(left, size_of_left), text_at(right, size_of_right));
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
        const like_pattern &pattern = table().pattern(text_of(both.front()));
        const auto from = std::ranges::find(table().columns(),
                                            std::size_t{sqlite3_value_subtype(both.back())}, &column::number);
        const value whole = from == table().columns().end() ? value{text_of(both.back())}
                                                            : held_in(from->value_in(table().record()));
        sqlite3_result_int(destination, pattern.fits(whole) ? 1 : 0);
    });
    if (result != SQLITE_OK)
        sqlite3_result_error_code(destination, result);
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
        if (action == SQLITE_READ && first == "r") {
            if (second == "ROWID" && !std::ranges::contains(table().columns(), second, &column::name))
                throw std::invalid_argument{"rowid is a name of SQLite, and no field"};
            return;
        }
        if (action == SQLITE_FUNCTION && second != "load_extension")
            return;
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

} // namespace

void pass_the_records_that_fit(const std::string &condition, std::istream &input,
                               const std::function<void(std::span<const char>)> &take)
{
    const database open = opened();
    // The line ends before the bracket, so that a comment in the condition does not hide it. The first form
    // refuses `1) order by (size`, which the second one would take.
    const statement alone = prepared(open, std::format("select (select ({}\n) from r)", condition));
    if (sqlite3_bind_parameter_count(alone.get()) != 0)
        throw std::invalid_argument{"the condition cannot have a parameter such as ?"};
    const statement whole = prepared(open, std::format("select 1 from r where ({}\n)", condition));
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
