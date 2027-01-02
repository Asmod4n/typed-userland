// What does not come from these tools: CBOR with keys, EDN and JSON. It is the one place that reads such an item, and
// it makes a type of `cbor::schema` of it. A path into a list or a map of somebody else is read here too.
#ifndef TYPED_FOREIGN_HPP
#define TYPED_FOREIGN_HPP

#include "record.hpp"

namespace typed::foreign
{

/// Appends the item as the tools pass it: as a record with its struct, or as a free record.
void take(std::span<const char> item, std::vector<char> &into);
/// The value of one item of any form.
[[nodiscard]] owned_value value_in(std::vector<char> item);
/// Says what the bytes are, where they are one whole item that no other kind of value holds.
[[nodiscard]] std::optional<other_kind> kind_of(bytes item);
/// What stands behind the tag of a secret that holds no bytes.
[[nodiscard]] owned_value content_of(const other_item &secret);
/// The items of a list, each as `take` makes it.
[[nodiscard]] std::vector<std::vector<char>> elements_of(const other_item &list);
[[nodiscard]] std::vector<owned_value> values_of(const other_item &list);
/// Two items can have one meaning and other bytes.
[[nodiscard]] bool have_one_meaning(std::span<const char> left, std::span<const char> right);
/// The place of the fault, where the text is no path (RFC 9535).
[[nodiscard]] std::optional<std::size_t> fault_of_the_path(std::string_view path);
/// The items of the list that the path names, each as `take` makes it. A null is a list with nothing in it, because many
/// programs write it so. Nothing comes where the item has no such place, and any other value there is an error.
[[nodiscard]] std::optional<std::vector<std::vector<char>>> list_at(std::span<const char> item, std::string_view path);
/// What the path names in the item, or null.
[[nodiscard]] owned_value find(std::span<const char> item, std::string_view path);

} // namespace typed::foreign

#endif
