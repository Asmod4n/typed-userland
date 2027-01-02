#include "formats.hpp"

#include "foreign.hpp"
#include "notation.hpp"

#include <map>

namespace typed
{

void throw_for_the_field(const cbor::decode_result &read)
{
    throw std::runtime_error{std::format("a field cannot be read: {}", make_error_code(read.ec).message())};
}

namespace
{

/// The format for each line of the list of the kinds, or nothing where the line has no struct.
using formats_of_the_list = std::array<const format_of_a_record *, every_kind.size()>;
const formats_of_the_list &format_of_each_kind()
{
    static const formats_of_the_list all = []<std::size_t... I>(std::index_sequence<I...>) {
        formats_of_the_list made{};
        ((made.at(place_of_the_tag(cbor::describe_members<std::tuple_element_t<I, every_record>>::tag)) =
              &format_for<std::tuple_element_t<I, every_record>>()),
         ...);
        return made;
    }(std::make_index_sequence<std::tuple_size_v<every_record>>{});
    return all;
}

constexpr head_of_a_format head_of_a_shape =
    head_with_the_tag<cbor::describe_members<shape_of_free_records>::tag>;
constexpr head_of_a_format head_of_a_free_record =
    head_with_the_tag<cbor::describe_members<free_record>::tag>;

cell_on_the_wire cell_of(const value &held)
{
    return std::visit(
        []<class T>(const T &one) -> cell_on_the_wire {
            if constexpr (std::same_as<T, cbor::ip_address>) {
                return std::visit([](const auto &address) -> cell_on_the_wire { return address; }, notation::wire_of(one));
            } else if constexpr (std::same_as<T, other_item>) {
                return item_on_the_wire{one.kind, std::as_bytes(std::span{one.item})};
            } else {
                return one;
            }
        },
        held);
}

} // namespace

value value_of(const cell_on_the_wire &held)
{
    return std::visit(
        []<class T>(const T &one) -> value {
            if constexpr (std::same_as<T, std::monostate>)
                return nullptr;
            else if constexpr (std::same_as<T, address_of_version_4> || std::same_as<T, address_of_version_6>)
                return cbor::ip_address{one.content};
            else if constexpr (std::same_as<T, item_on_the_wire>) {
                std::vector<char> item(std::from_range, one.item | std::views::transform([](std::byte each) {
                                                            return std::to_integer<char>(each);
                                                        }));
                // A tool works with the time itself. Its own bytes go out with the whole record only.
                if (one.kind == other_kind::time)
                    return std::get<time_point>(foreign::value_in(std::move(item)).held);
                return other_item{one.kind, std::move(item)};
            } else
                return one;
        },
        held);
}

namespace
{

/// The names of one shape can take many times the bytes that they had on the wire, so this counts what they take.
constexpr std::size_t greatest_size_of_all_names = 256UZ * 1024UZ * 1024UZ;
constexpr std::size_t greatest_size_of_a_key = sizeof(owned_value) + sizeof(std::string);
/// The shapes that this program has read or made.
struct known_shapes {
    std::size_t room = greatest_size_of_all_names;
    std::map<std::uint64_t, std::shared_ptr<const shape_of_a_record>> by_number;
    std::shared_ptr<const shape_of_a_record> last;
};
known_shapes &shapes()
{
    static known_shapes all;
    return all;
}

} // namespace

const std::shared_ptr<const shape_of_a_record> &shape_with(std::uint64_t number)
{
    known_shapes &known = shapes();
    if (!known.last || known.last->number != number) {
        const auto found = known.by_number.find(number);
        if (found == known.by_number.end())
            throw std::runtime_error{"a record came before the item with the names of its fields"};
        known.last = found->second;
    }
    return known.last;
}

namespace
{

const std::shared_ptr<const shape_of_a_record> &shape_with_the_keys(std::uint64_t number, std::string_view text)
{
    const std::optional<owned_value> list = value_from_edn(text);
    const auto *const keys = list ? std::get_if<other_item>(&list->held) : nullptr;
    if (keys == nullptr || keys->kind != other_kind::list)
        throw std::runtime_error{std::format("{:?} is no list of keys", text)};
    auto made = std::make_shared<shape_of_a_record>(number, std::string{text}, foreign::values_of(*keys));
    for (const owned_value &key : made->keys)
        made->keys_in_edn.push_back(edn_of(key.held));
    known_shapes &known = shapes();
    const std::size_t taken = sizeof(shape_of_a_record) + 3 * text.size() + made->keys.size() * greatest_size_of_a_key;
    if (taken > known.room)
        throw std::runtime_error{"the names of the fields of all records take more than 256 MiB"};
    known.room -= taken;
    known.last = made;
    return known.by_number.insert_or_assign(number, std::move(made)).first->second;
}

/// An item goes out with its own bytes, also a time that says more than a time point can.
std::string edn_of_the_cell(const cell_on_the_wire &held)
{
    const auto *const item = std::get_if<item_on_the_wire>(&held);
    if (item == nullptr)
        return edn_of(value_of(held));
    const std::vector<char> characters(std::from_range, item->item | std::views::transform([](std::byte each) {
                                                            return std::to_integer<char>(each);
                                                        }));
    std::string text;
    add_the_item(text, characters);
    return text;
}

std::string text_of_the_free(const free_record &one)
{
    const std::shared_ptr<const shape_of_a_record> shape = shape_with(one.shape);
    std::string text;
    if (shape->keys.empty() && one.cells.size() == 1)
        return edn_of_the_cell(one.cells.front());
    if (one.kind != 0)
        std::format_to(std::back_inserter(text), "{}(", one.kind);
    text += '{';
    std::string_view between;
    for (const auto &[key, held] : std::views::zip(shape->keys_in_edn, one.cells)) {
        if (std::holds_alternative<std::monostate>(held))
            continue;
        std::format_to(std::back_inserter(text), "{}{}: {}", std::exchange(between, ", "), key,
                       edn_of_the_cell(held));
    }
    text += one.kind != 0 ? "})" : "}";
    return text;
}

void append(std::vector<char> &into, std::uint32_t kind, std::string_view shape, std::span<const value> held,
            bool null_is_no_field)
{
    free_record made{kind, shape_from(shape)->number, {}};
    made.cells.reserve(held.size());
    for (const value &one : held)
        made.cells.push_back(null_is_no_field && std::holds_alternative<std::nullptr_t>(one) ? cell_on_the_wire{} : cell_of(one));
    cbor::schema::encode(into, made);
}

} // namespace

void add_the_item(std::string &text, std::span<const char> item)
{
    std::string made;
    const cbor::decode_result read = cbor::diagnose(made, item);
    if (!read)
        throw std::runtime_error{std::format("an item has no text: {}", make_error_code(read.ec).message())};
    text += made;
}

const format_of_a_record *format_of(std::span<const char> item)
{
    // The next record mostly has the format of the one before.
    static head_of_a_format head_before{};
    static const format_of_a_record *format_before = nullptr;
    if (!std::ranges::starts_with(item, head_before)) {
        const std::optional<std::size_t> place = place_of_the_kind(item);
        if (!place)
            return nullptr;
        format_before = format_of_each_kind().at(*place);
        head_before = every_head.at(*place);
    }
    return format_before;
}

bool is_a_known_field(std::string_view name)
{
    return std::ranges::any_of(format_of_each_kind(), [name](const format_of_a_record *format) {
        return format != nullptr && std::ranges::contains(format->names, name);
    });
}

bool starts_a_free_record(std::span<const char> item) noexcept
{
    return std::ranges::starts_with(item, head_of_a_free_record);
}

cbor::decode_result check_a_free_record(std::span<const char> item)
{
    // The next record mostly has as many cells, so the memory stays.
    static free_record one;
    const cbor::decode_result read = cbor::schema::decode(item, one);
    if (!read)
        return read;
    const std::shared_ptr<const shape_of_a_record> &shape = shape_with(one.shape);
    if (one.cells.size() != std::ranges::max(shape->keys.size(), 1UZ) && !(shape->keys.empty() && one.cells.empty()))
        throw std::runtime_error{"a record has another count of values than of keys"};
    notation::check(one.cells);
    return read;
}

std::optional<std::size_t> shape_of_a_record::place_of(const value &key) const
{
    const auto found = std::ranges::find_if(keys, [&](const owned_value &one) { return are_equal(one.held, key); });
    if (found == keys.end())
        return std::nullopt;
    return std::bit_cast<std::size_t>(std::ranges::distance(keys.begin(), found));
}

std::shared_ptr<const shape_of_a_record> shape_from(std::string_view text)
{
    known_shapes &known = shapes();
    if (known.last && known.last->text == text)
        return known.last;
    // The number has to be another one for every other text, and nothing else: a reader never computes it.
    std::string source{text};
    while (true) {
        const std::uint64_t number = std::hash<std::string>{}(source);
        const auto found = known.by_number.find(number);
        if (found == known.by_number.end())
            return shape_with_the_keys(number, text);
        if (found->second->text == text)
            return known.last = found->second;
        source += ' ';
    }
}

bool starts_a_shape(std::span<const char> item) noexcept
{
    return std::ranges::starts_with(item, head_of_a_shape);
}

cbor::decode_result learn_the_shape(std::span<const char> item)
{
    shape_of_free_records one;
    const cbor::decode_result read = cbor::schema::decode(item, one);
    if (!read)
        return read;
    const std::map<std::uint64_t, std::shared_ptr<const shape_of_a_record>> &known = shapes().by_number;
    const auto found = known.find(one.number);
    if (found == known.end())
        shape_with_the_keys(one.number, one.keys);
    else if (found->second->text != one.keys)
        throw std::runtime_error{"two lists of names of fields have one number"};
    return read;
}

std::uint64_t number_of_the_shape(std::span<const char> record)
{
    std::uint64_t number = 0;
    const cbor::decode_result read = cbor::schema::at_path<"$.shape", free_record>(record, number);
    if (!read)
        throw_for_the_field(read);
    return number;
}

void append_the_shape_of(std::span<const char> record, std::vector<char> &into)
{
    const std::shared_ptr<const shape_of_a_record> &shape = shape_with(number_of_the_shape(record));
    cbor::schema::encode(into, shape_of_free_records{shape->number, shape->text});
}

std::string text_of_the_shape(std::span<const value> keys)
{
    std::string text = "[";
    std::string_view between;
    for (const value &key : keys) {
        text += std::exchange(between, ", ");
        text += edn_of(key);
    }
    return text + "]";
}

void append_a_free_record(std::vector<char> &into, std::uint32_t kind, std::string_view shape,
                          std::span<const value> held)
{
    append(into, kind, shape, held, true);
}
void append_a_record_as_it_came(std::vector<char> &into, std::uint32_t kind, std::string_view shape,
                                std::span<const value> held)
{
    append(into, kind, shape, held, false);
}

fields_of_a_record fields_of(std::span<const char> item)
{
    fields_of_a_record all;
    if (const format_of_a_record *const format = format_of(item)) {
        for (const auto &[name, reader] : std::views::zip(format->names, format->readers)) {
            owned_value held = reader(item);
            if (std::holds_alternative<std::nullptr_t>(held.held))
                continue;
            all.keys.emplace_back(name);
            all.held.push_back(std::move(held));
        }
        return all;
    }
    const auto one = whole_as<free_record>(item);
    all.shape = shape_with(one.shape);
    if (all.shape->keys.empty() && one.cells.size() == 1) {
        all.keys.emplace_back(std::string_view{"$"});
        all.held.emplace_back(value_of(one.cells.front()));
        return all;
    }
    for (const auto &[key, held] : std::views::zip(all.shape->keys, one.cells)) {
        if (std::holds_alternative<std::monostate>(held))
            continue;
        all.keys.push_back(key.held);
        all.held.emplace_back(value_of(held));
    }
    return all;
}

bool is_a_record(std::span<const char> item)
{
    if (format_of(item) != nullptr)
        return true;
    const auto one = whole_as<free_record>(item);
    return one.cells.empty() || !shape_with(one.shape)->keys.empty();
}

std::string edn_of(const value &held)
{
    return std::visit(
        []<class T>(const T &one) -> std::string {
            std::string text;
            if constexpr (std::same_as<T, other_item>)
                add_the_item(text, one.item);
            else
                notation::add(text, one);
            return text;
        },
        held);
}

std::string edn_of_the_record(std::span<const char> item)
{
    if (const format_of_a_record *const format = format_of(item)) {
        std::string text;
        format->write_edn(text, item);
        return text;
    }
    return text_of_the_free(whole_as<free_record>(item));
}

field_name::field_name(std::string_view argument)
    : argument_{argument},
      path_{argument.starts_with('$') ? std::string{argument} : std::format("$.{}", argument)}
{
    const auto is_plain = [](char each) { return std::isalnum(each, std::locale::classic()) || each == '_'; };
    std::vector<char> own(std::from_range, argument);
    const std::string_view name{own};
    if (const std::optional<std::size_t> fault = foreign::fault_of_the_path(path_)) {
        std::optional<owned_value> key;
        if (!argument.starts_with('$'))
            key = value_from_edn(argument);
        if (!key)
            throw std::invalid_argument{
                std::format("{:?} is no path and no key: see character {}", path_, *fault)};
        key_ = std::move(*key);
        path_.clear();
        return;
    }
    if (std::ranges::all_of(argument, is_plain))
        path_.clear();
    key_ = owned_value{std::move(own), value{name}};
}

field_name field_name::of_the_key(std::string_view name)
{
    field_name made;
    made.argument_ = name;
    std::vector<char> own(std::from_range, name);
    const std::string_view view{own};
    made.key_ = owned_value{std::move(own), value{view}};
    return made;
}

owned_value field_name::in_a_record_with_a_struct(const format_of_a_record &format, std::span<const char> item) const
{
    if (&format != format_before_) {
        format_before_ = &format;
        shape_before_.reset();
        reader_ = nullptr;
        if (const auto *const wanted = std::get_if<std::string_view>(&key_.held))
            for (const auto &[name, reader] : std::views::zip(format.names, format.readers))
                if (name == *wanted)
                    reader_ = reader;
    }
    return reader_ != nullptr ? reader_(item) : owned_value{};
}

owned_value field_name::in_a_free_record(std::span<const char> item) const
{
    const std::uint64_t shape = number_of_the_shape(item);
    if (shape_before_ != shape) {
        format_before_ = nullptr;
        shape_before_ = shape;
        place_ = shape_with(shape)->place_of(key_.held);
    }
    if (!place_)
        return {};
    cell_on_the_wire held;
    const cbor::decode_result read = cbor::schema::at_path<"$.cells[{}]", free_record>(item, held, *place_);
    if (!read)
        throw_for_the_field(read);
    return owned_value{value_of(held)};
}

std::vector<char> with_its_names(std::span<const char> item)
{
    std::vector<char> made;
    const cbor::decode_result read = cbor::parse_edn(made, edn_of_the_record(item));
    if (!read)
        throw_for_the_field(read);
    return made;
}

std::optional<owned_value> field_name::find_in(std::span<const char> item) const
{
    owned_value found;
    if (path_.empty() && starts_a_free_record(item)) {
        found = in_a_free_record(item);
    } else if (const format_of_a_record *const format = path_.empty() ? format_of(item) : nullptr) {
        found = in_a_record_with_a_struct(*format, item);
    } else {
        found = foreign::find(with_its_names(item), path_);
    }
    if (std::holds_alternative<std::nullptr_t>(found.held))
        return std::nullopt;
    return found;
}

void field_name::throw_that_no_record_has_it() const
{
    throw std::invalid_argument{std::format("no record has the field {:?}", argument_)};
}

} // namespace typed
