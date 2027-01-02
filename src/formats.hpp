// The records on the wire. Each one is a type of `cbor::schema`, so a field is a jump to its place and no search.
// A record with a struct of its own says with its tag which one it is. Every other record is a `free_record`.
#ifndef TYPED_FORMATS_HPP
#define TYPED_FORMATS_HPP

#include "records.hpp"

#include <memory>

namespace typed
{

/// What every value of a field is, where the type of the member says it.
enum class sort_of_value : std::uint8_t { number, logic, text, byte_string, time, address, list };

/// What the program knows of a record with a struct, made while it is compiled.
struct format_of_a_record {
    std::uint64_t tag;
    std::span<const std::string_view> names;
    /// Checks the whole record. The offset is its end.
    cbor::decode_result (*check)(std::span<const char>);
    /// One for each name: jumps to the field. A field that the record does not have is null.
    std::span<owned_value (*const)(std::span<const char>)> readers;
    /// One for each name. Nothing, where one record has another sort than the next one.
    std::span<const std::optional<sort_of_value>> sorts;
    /// One for each name: the values, where there are only a few.
    std::span<const std::span<const std::string_view>> words;
    std::span<const bool> can_be_absent;
    void (*write_edn)(std::string &, std::span<const char>);
};

/// Each record has a file of its own for the compiler (src/format.cpp): in a large one it does not put the small
/// functions of the library into the large ones, and the check of a record then takes ten times as long.
template <class Record> [[nodiscard]] const format_of_a_record &format_for() noexcept;

/// The format of a record with a struct, or nothing.
[[nodiscard]] const format_of_a_record *format_of(std::span<const char> item);
/// Says whether a record of these tools has a field with this name.
[[nodiscard]] bool is_a_known_field(std::string_view name);
/// Says whether the item starts as a record with free fields.
[[nodiscard]] bool starts_a_free_record(std::span<const char> item) noexcept;
[[nodiscard]] cbor::decode_result check_a_free_record(std::span<const char> item);

/// The keys of the records with one shape.
struct shape_of_a_record {
    std::uint64_t number;
    std::string text;
    std::vector<owned_value> keys;
    std::vector<std::string> keys_in_edn;
    /// The place of the key. Of a key that stands twice, the first counts.
    [[nodiscard]] std::optional<std::size_t> place_of(const value &key) const;
};
/// The shape that a text names. The text of a shape comes again and again, so it is read once.
[[nodiscard]] std::shared_ptr<const shape_of_a_record> shape_from(std::string_view text);
[[nodiscard]] const std::shared_ptr<const shape_of_a_record> &shape_with(std::uint64_t number);
[[nodiscard]] value value_of(const cell_on_the_wire &held);
/// The item that names a shape for the records behind it.
[[nodiscard]] bool starts_a_shape(std::span<const char> item) noexcept;
/// The offset is the end of the item.
[[nodiscard]] cbor::decode_result learn_the_shape(std::span<const char> item);
/// Appends the item for the shape of this record.
void append_the_shape_of(std::span<const char> record, std::vector<char> &into);
[[nodiscard]] std::uint64_t number_of_the_shape(std::span<const char> record);
[[nodiscard]] std::string text_of_the_shape(std::span<const value> keys);

/// Appends one record. A null of `held` is a field that the record does not have.
void append_a_free_record(std::vector<char> &into, std::uint32_t kind, std::string_view shape,
                          std::span<const value> held);
/// The same, where a null is a null.
void append_a_record_as_it_came(std::vector<char> &into, std::uint32_t kind, std::string_view shape,
                                std::span<const value> held);

/// All the fields of a record that it has, in their order.
struct fields_of_a_record {
    std::shared_ptr<const shape_of_a_record> shape;
    std::vector<value> keys;
    std::vector<owned_value> held;
};
/// An item that is no record is one field with the name `$`, the root in a path.
[[nodiscard]] fields_of_a_record fields_of(std::span<const char> item);
/// Says whether the item is a record and no other item of CBOR.
[[nodiscard]] bool is_a_record(std::span<const char> item);

[[noreturn]] void throw_for_the_field(const cbor::decode_result &read);
/// The whole struct. The record has to have its tag. `made` keeps its memory for the next one.
template <class Record> void read_the_whole(std::span<const char> item, Record &made)
{
    const cbor::decode_result read = cbor::schema::decode(item, made);
    if (!read)
        throw std::runtime_error{std::format("a record cannot be read: {}", make_error_code(read.ec).message())};
}
template <class Record> [[nodiscard]] Record whole_as(std::span<const char> item)
{
    Record made{};
    read_the_whole(item, made);
    return made;
}

/// The library writes the notation. This is for one item with no field in it.
void add_the_item(std::string &text, std::span<const char> item);
[[nodiscard]] std::string edn_of(const value &held);
/// The text of a whole record.
[[nodiscard]] std::string edn_of_the_record(std::span<const char> item);
/// The record as a map, for a path into it.
[[nodiscard]] std::vector<char> with_its_names(std::span<const char> item);

/// The field that an argument of the command line names. It is a path: `size` is `$.size`, `user.name` is
/// `$.user.name`, and a text that starts with `$` is a JSONPath query as it stands. An argument that is no
/// path is a key in the diagnostic notation: `7`, `h'ff'`, `[1, 2]`, `"a b"`.
class field_name
{
  public:
    explicit field_name(std::string_view argument);
    /// The key with exactly this name.
    [[nodiscard]] static field_name of_the_key(std::string_view name);

    [[nodiscard]] std::string_view argument() const noexcept { return argument_; }
    /// The key under which a new record holds this field.
    [[nodiscard]] const value &key() const noexcept { return key_.held; }

    /// The one place that reads a field. An item that cannot have this field, and a null, are no field. The
    /// place of the field is looked up once for each format and each shape.
    [[nodiscard]] std::optional<owned_value> find_in(std::span<const char> item) const;

    [[noreturn]] void throw_that_no_record_has_it() const;

  private:
    field_name() = default;
    [[nodiscard]] owned_value in_a_record_with_a_struct(const format_of_a_record &format,
                                                        std::span<const char> item) const;
    [[nodiscard]] owned_value in_a_free_record(std::span<const char> item) const;

    std::string argument_;
    /// Empty, where the field is a key and no path into a field.
    std::string path_;
    owned_value key_;
    /// Where the last record had the field. The next one mostly has the same format and the same shape.
    mutable const format_of_a_record *format_before_ = nullptr;
    mutable owned_value (*reader_)(std::span<const char>) = nullptr;
    mutable std::optional<std::uint64_t> shape_before_;
    mutable std::optional<std::size_t> place_;
};

} // namespace typed

#endif
