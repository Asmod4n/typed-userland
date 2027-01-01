// Every record that these tools make, each with its tag. A program in C++ that includes this file reads the
// output of a tool as the struct: `typed::records::file file; cbor::schema::decode(item, file);`. Each member of
// a fixed size stands at a place that the compiler knows, and each other one behind a table of places.
//
// The tag names one format and one version of it. A changed member is a new version: a new struct with the
// next number, and a line in kinds.inc. A record that changed without them does not compile (shapes.hpp).
#ifndef TYPED_RECORDS_HPP
#define TYPED_RECORDS_HPP

#include "record.hpp"

#include <map>
#include <tuple>

namespace typed
{

using owned_bytes = std::vector<std::byte>;
/// `TAG(null)`, and the value only where the user asked for it.
using secret = cbor::tagged_item<std::optional<owned_bytes>, tag_of_a_secret>;
using piece = std::variant<owned_bytes, secret>;
/// An argument with a secret in it is the array of its pieces: ['--password=', TAG(null)].
using guarded_text = std::variant<owned_bytes, secret, std::vector<piece>>;

/// The addresses of a cell on the wire (RFC 9164, section 3.1.1).
inline constexpr std::uint64_t tag_of_version_4 = 52;
inline constexpr std::uint64_t tag_of_version_6 = 54;
inline constexpr std::size_t size_of_version_4 = 4;
inline constexpr std::size_t size_of_version_6 = 16;
using address_of_version_4 = cbor::tagged_item<std::array<std::byte, size_of_version_4>, tag_of_version_4>;
using address_of_version_6 = cbor::tagged_item<std::array<std::byte, size_of_version_6>, tag_of_version_6>;

/// A `std::optional` of `cbor::schema` has no fixed size, and with one, no member behind it has a place that the
/// compiler knows. This one has the size of its type, also where nothing is there. The bool says whether something is.
template <class T> using fixed_optional = std::pair<bool, T>;
template <class T> inline constexpr bool is_a_fixed_optional = false;
template <class T> inline constexpr bool is_a_fixed_optional<std::pair<bool, T>> = true;

template <class T> [[nodiscard]] constexpr fixed_optional<T> fixed(const std::optional<T> &one)
{
    return {one.has_value(), one.value_or(T{})};
}
template <class T> [[nodiscard]] constexpr std::optional<T> optional_from(const fixed_optional<T> &one)
{
    return one.first ? std::optional{one.second} : std::nullopt;
}

/// An address with the same size for both versions. The bytes behind one of IPv4 say nothing.
enum class version_of_ip : std::uint8_t { four, six };
using ip_address = std::pair<version_of_ip, std::array<std::byte, size_of_version_6>>;

[[nodiscard]] inline ip_address fixed(const cbor::ip_address &one)
{
    ip_address made{one.is_v4() ? version_of_ip::four : version_of_ip::six, {}};
    std::ranges::copy(one.octets(), made.second.begin());
    return made;
}
[[nodiscard]] inline cbor::ip_address address_in(const ip_address &one)
{
    if (one.first == version_of_ip::six)
        return cbor::ip_address{one.second};
    if (one.first != version_of_ip::four)
        throw std::runtime_error{"an address has an unknown version"};
    std::array<std::byte, size_of_version_4> octets{};
    std::ranges::copy(one.second | std::views::take(octets.size()), octets.begin());
    return cbor::ip_address{octets};
}

/// A field that has one of a few words is a number of one byte on the wire. The words stand in the order of the
/// numbers. A new word is a new version of the format, as src/kinds.inc has them.
template <class Word> inline constexpr std::array<std::string_view, 0> words_for{};
template <class Word>
concept one_of_a_few_words = std::is_enum_v<Word> && !words_for<Word>.empty();

template <one_of_a_few_words Word> [[nodiscard]] constexpr std::optional<Word> word_from(std::string_view text)
{
    for (const auto &[number, word] : std::views::zip(std::views::iota(std::underlying_type_t<Word>{}), words_for<Word>))
        if (word == text)
            return Word{number};
    return std::nullopt;
}
template <one_of_a_few_words Word> [[nodiscard]] constexpr std::string_view text_of_the_word(Word word)
{
    const std::size_t place = std::to_underlying(word);
    if (place >= words_for<Word>.size())
        throw std::runtime_error{"a field has a number that stands for no word"};
    return words_for<Word>.at(place);
}

enum class kind_of_a_file : std::uint8_t { file, folder, link, block, character, pipe, socket, unknown };
template <>
inline constexpr auto words_for<kind_of_a_file> = std::to_array<std::string_view>(
    {"file", "folder", "link", "block", "character", "pipe", "socket", "unknown"});

enum class state_of_a_process : std::uint8_t {
    unknown,
    running,
    sleeping,
    waiting_for_a_device,
    stopped,
    traced,
    zombie,
    dead,
    idle
};
template <>
inline constexpr auto words_for<state_of_a_process> =
    std::to_array<std::string_view>({"unknown", "running", "sleeping", "waiting for a device", "stopped", "traced",
                                     "zombie", "dead", "idle"});

enum class scheduling_of_a_process : std::uint8_t {
    unknown,
    other,
    first_in_first_out,
    round_robin,
    batch,
    idle,
    deadline,
    extended
};
template <>
inline constexpr auto words_for<scheduling_of_a_process> = std::to_array<std::string_view>(
    {"unknown", "other", "first in, first out", "round robin", "batch", "idle", "deadline", "extended"});

enum class algorithm_of_a_digest : std::uint8_t { b2, md5, sha1, sha224, sha256, sha384, sha512 };
template <>
inline constexpr auto words_for<algorithm_of_a_digest> =
    std::to_array<std::string_view>({"b2", "md5", "sha1", "sha224", "sha256", "sha384", "sha512"});

enum class change_of_a_file : std::uint8_t {
    unknown,
    unchanged,
    modified,
    type_changed,
    added,
    deleted,
    renamed,
    copied,
    unmerged,
    untracked,
    ignored
};
template <>
inline constexpr auto words_for<change_of_a_file> =
    std::to_array<std::string_view>({"unknown", "unchanged", "modified", "type changed", "added", "deleted", "renamed",
                                     "copied", "unmerged", "untracked", "ignored"});

enum class protocol_of_a_socket : std::uint8_t { tcp, udp };
template <>
inline constexpr auto words_for<protocol_of_a_socket> = std::to_array<std::string_view>({"tcp", "udp"});

enum class state_of_a_socket : std::uint8_t {
    unknown,
    established,
    syn_sent,
    syn_received,
    fin_wait_1,
    fin_wait_2,
    time_wait,
    closed,
    close_wait,
    last_ack,
    listen,
    closing,
    unconnected
};
template <>
inline constexpr auto words_for<state_of_a_socket> = std::to_array<std::string_view>(
    {"unknown", "established", "syn-sent", "syn-received", "fin-wait-1", "fin-wait-2", "time-wait", "closed",
     "close-wait", "last-ack", "listen", "closing", "unconnected"});

enum class state_of_a_module : std::uint8_t { unknown, live, loading, unloading };
template <>
inline constexpr auto words_for<state_of_a_module> =
    std::to_array<std::string_view>({"unknown", "live", "loading", "unloading"});

enum class use_of_a_file : std::uint8_t { descriptor, working_folder, root_folder, executable };
template <>
inline constexpr auto words_for<use_of_a_file> =
    std::to_array<std::string_view>({"descriptor", "working folder", "root folder", "executable"});

/// A text that nobody has checked for UTF-8 comes as its bytes where it is not.
using text_or_bytes = std::variant<std::string_view, bytes>;

/// An `other_item` on the wire.
struct item_on_the_wire {
    other_kind kind{};
    bytes item;
};

/// A value on the wire. The first kind says that the record does not have the field.
using cell_on_the_wire = std::variant<std::monostate, std::nullptr_t, bool, std::uint64_t, std::int64_t, double, std::string_view,
                          bytes, time_point, address_of_version_4, address_of_version_6, secret_view, item_on_the_wire>;

/// A record whose fields nobody knew when this program was compiled: a line of the log of somebody else, an
/// answer of tuql, what an original such as lsblk gives.
struct free_record {
    /// The number of the format from kinds.inc, or 0.
    std::uint32_t kind{};
    /// The number of a `shape_of_free_records` that came before. All the records with one shape have a field at one
    /// place, so a reader looks for its name once.
    std::uint64_t shape{};
    std::vector<cell_on_the_wire> cells;
};

/// It stands before the first record of each shape. Two streams behind each other can both have it, so a reader takes
/// it again, and it refuses a number with other keys than before.
struct shape_of_free_records {
    std::uint64_t number{};
    /// The keys as an array in EDN: `["id", "name"]`. An item that is no map has no key and one cell.
    std::string_view keys;
};

} // namespace typed

namespace typed::records
{

/// An error of any tool. Its key `error` tells it from a result where both go into one pipe.
struct error {
    std::string error;
    std::string_view tool;
    std::optional<bytes> path;
};

/// ls, stat and find. A name is a byte string, because a name on Linux is no text: it need not be UTF-8.
struct file {
    bytes path;
    bytes name;
    kind_of_a_file type;
    bool hidden;
    std::uint32_t permissions;
    std::optional<std::string_view> user;
    std::optional<std::string_view> group;
    std::uint32_t user_id;
    std::uint32_t group_id;
    std::uint64_t size;
    std::uint64_t allocated;
    std::uint32_t links;
    std::uint64_t inode;
    std::uint64_t device;
    fixed_optional<time_point> modified;
    fixed_optional<time_point> accessed;
    fixed_optional<time_point> changed;
    fixed_optional<time_point> created;
    std::optional<bytes> target;
};

/// du
struct usage {
    bytes path;
    std::uint64_t allocated;
    std::uint64_t size;
};

/// df
struct mount {
    bytes source;
    bytes target;
    std::string_view type;
    std::uint64_t device;
    /// Another mount lies on it, so nobody can reach it, and it has no sizes. Absent where the kernel does not say it.
    fixed_optional<bool> covered;
    fixed_optional<std::uint64_t> size;
    fixed_optional<std::uint64_t> used;
    fixed_optional<std::uint64_t> available;
    fixed_optional<std::uint64_t> used_percent;
    fixed_optional<std::uint64_t> inodes;
    fixed_optional<std::uint64_t> inodes_used;
    fixed_optional<std::uint64_t> inodes_available;
    fixed_optional<std::uint64_t> inodes_used_percent;
};

struct thread {
    std::int64_t id{};
    owned_bytes name;
    state_of_a_process state{};
    double cpu_seconds{};
};

/// ps and top. The sizes are in bytes. What the kernel shows to the owner and to root only can be absent.
struct process {
    std::int64_t id;
    std::int64_t parent;
    bytes name;
    std::vector<guarded_text> arguments;
    std::optional<owned_bytes> executable;
    /// The file has no name any more. The kernel says it in the text of the name, and a real name can look the same.
    fixed_optional<bool> executable_deleted;
    state_of_a_process state;
    std::optional<std::string> user;
    fixed_optional<std::uint32_t> user_id;
    std::optional<std::string> real_user;
    fixed_optional<std::uint32_t> real_user_id;
    std::optional<std::string> group;
    fixed_optional<std::uint32_t> group_id;
    std::optional<std::string> real_group;
    fixed_optional<std::uint32_t> real_group_id;
    std::optional<std::string> terminal;
    fixed_optional<std::int64_t> terminal_process_group;
    std::int64_t session;
    std::int64_t process_group;
    std::int64_t threads;
    std::vector<thread> thread_list;
    std::int64_t priority;
    std::int64_t nice;
    scheduling_of_a_process scheduling;
    std::int64_t realtime_priority;
    std::int64_t processor;
    std::int64_t kernel_flags;
    std::int64_t exit_signal;
    time_point started;
    /// `user_seconds` and `kernel_seconds` together.
    double cpu_seconds;
    double user_seconds;
    double kernel_seconds;
    double guest_seconds;
    /// Of the children that have ended and that this process has waited for.
    double user_seconds_of_children;
    double kernel_seconds_of_children;
    double guest_seconds_of_children;
    double seconds_waiting_for_devices;
    /// Of one processor, so a process with several threads can have more than 100. Only top has it.
    fixed_optional<double> cpu_percent;
    std::int64_t resident;
    std::int64_t virtual_size;
    fixed_optional<std::uint64_t> shared;
    fixed_optional<std::uint64_t> swapped;
    fixed_optional<std::uint64_t> locked;
    fixed_optional<std::uint64_t> resident_limit;
    std::int64_t minor_faults;
    std::int64_t major_faults;
    std::int64_t minor_faults_of_children;
    std::int64_t major_faults_of_children;
    /// Every byte that went through a call to read or write, also from a pipe or a cache.
    fixed_optional<std::uint64_t> read;
    fixed_optional<std::uint64_t> written;
    fixed_optional<std::uint64_t> read_from_devices;
    fixed_optional<std::uint64_t> written_to_devices;
};

/// id
struct membership {
    std::uint32_t user_id{};
    std::optional<std::string> user;
    std::uint32_t group_id{};
    std::optional<std::string> group;
    bool primary{};
};

/// who
struct login {
    bytes user;
    bytes terminal;
    bytes host;
    time_point since;
};

/// uname
struct system {
    std::string system;
    std::string node;
    std::string release;
    std::string version;
    std::string machine;
};

/// env and printenv
struct variable {
    bytes name;
    /// Absent where the entry has no `=`.
    std::optional<guarded_text> value;
};

/// wc
struct count_of_records {
    std::uint64_t records;
    std::uint64_t bytes;
};

/// wc with names of files
struct count_of_a_file {
    typed::bytes path;
    std::uint64_t lines;
    std::uint64_t words;
    std::uint64_t bytes;
};

/// A plain text that goes into where. The text has no end of a line in it.
struct line_of_a_text {
    std::uint64_t number;
    text_or_bytes text;
};

/// date
struct time {
    time_point time;
    std::optional<std::string> zone;
    std::optional<std::string> abbreviation;
    fixed_optional<std::int64_t> offset_seconds;
};

/// free
struct memory {
    std::uint64_t total;
    std::uint64_t used;
    std::uint64_t free;
    std::uint64_t shared;
    std::uint64_t buffers;
    std::uint64_t cache;
    std::uint64_t available;
    std::uint64_t swap_total;
    std::uint64_t swap_used;
    std::uint64_t swap_free;
};

/// uptime
struct load {
    double up_seconds;
    double load_1_minute;
    double load_5_minutes;
    double load_15_minutes;
    /// Absent where the system keeps no list of them.
    fixed_optional<std::uint64_t> logins;
};

/// sha256sum and its relatives
struct digest {
    bytes path;
    algorithm_of_a_digest algorithm;
    bytes digest;
};

/// git log
struct commit {
    std::string_view commit;
    std::string_view tree;
    std::vector<std::string_view> parents;
    text_or_bytes author;
    text_or_bytes author_email;
    fixed_optional<time_point> authored;
    text_or_bytes committer;
    text_or_bytes committer_email;
    fixed_optional<time_point> committed;
    std::vector<text_or_bytes> refs;
    text_or_bytes subject;
    text_or_bytes body;
};

/// git status
struct change {
    bytes path;
    std::optional<bytes> original_path;
    change_of_a_file staged;
    change_of_a_file unstaged;
};

struct owner_of_a_socket {
    std::int64_t id{};
    bytes name;
};

/// ss
struct socket {
    protocol_of_a_socket protocol;
    state_of_a_socket state;
    ip_address local;
    std::uint16_t local_port;
    ip_address remote;
    std::uint16_t remote_port;
    std::uint64_t receive_queue;
    std::uint64_t send_queue;
    std::optional<std::string_view> user;
    fixed_optional<std::uint32_t> user_id;
    fixed_optional<std::uint64_t> inode;
    std::vector<owner_of_a_socket> processes;
};

/// vmstat. The counters and the seconds of all processors run since the start of the system.
struct activity {
    std::uint64_t running;
    std::uint64_t blocked;
    std::uint64_t memory_free;
    std::uint64_t buffers;
    std::uint64_t cache;
    std::uint64_t swap_used;
    std::uint64_t swapped_in;
    std::uint64_t swapped_out;
    std::uint64_t read_from_devices;
    std::uint64_t written_to_devices;
    std::uint64_t interrupts;
    std::uint64_t context_switches;
    std::uint64_t processes_started;
    double user_seconds;
    double nice_seconds;
    double kernel_seconds;
    double idle_seconds;
    double seconds_waiting_for_devices;
    double interrupt_seconds;
    double soft_interrupt_seconds;
    double stolen_seconds;
};

/// lsmod
struct kernel_module {
    std::string_view name;
    std::uint64_t size;
    std::uint64_t uses;
    std::vector<std::string_view> used_by;
    state_of_a_module state;
};

/// lspci. The names come from the list pci.ids, where the system has one.
struct pci_device {
    std::string slot;
    std::uint32_t vendor_id;
    std::uint32_t device_id;
    std::uint32_t class_id;
    std::uint32_t revision;
    fixed_optional<std::uint32_t> subsystem_vendor_id;
    fixed_optional<std::uint32_t> subsystem_device_id;
    std::optional<text_or_bytes> vendor;
    std::optional<text_or_bytes> device;
    std::optional<std::string> driver;
};

/// lsusb. `manufacturer` and `product` are what the device says of itself.
struct usb_device {
    std::string port;
    std::uint32_t bus;
    std::uint32_t number;
    std::uint32_t vendor_id;
    std::uint32_t product_id;
    std::uint32_t class_id;
    std::optional<text_or_bytes> manufacturer;
    std::optional<text_or_bytes> product;
    std::optional<text_or_bytes> serial;
    std::optional<text_or_bytes> vendor_name;
    std::optional<text_or_bytes> product_name;
    fixed_optional<double> megabits_per_second;
};

/// lsof
struct open_file {
    std::int64_t process;
    bytes process_name;
    std::optional<std::string_view> user;
    fixed_optional<std::uint32_t> user_id;
    /// `descriptor`, `working folder`, `root folder` or `executable`.
    use_of_a_file use;
    fixed_optional<std::uint32_t> descriptor;
    fixed_optional<bool> reads;
    fixed_optional<bool> writes;
    /// The path, or what the kernel says for a file with no path, such as `socket:[1234]`. Absent for a file that the
    /// kernel shows and whose name it does not say to this user.
    std::optional<bytes> target;
    /// Absent for what never had a name, and where nobody can say it.
    fixed_optional<bool> deleted;
};

/// What the list of the secrets has for one program: data/secrets.edn.
struct rules_of_a_program {
    std::string program;
    std::map<std::string, std::string> arguments;
    std::optional<std::vector<std::string>> attached;
    std::optional<std::map<std::string, std::string>> environment;
};

} // namespace typed::records

// 100000 + 100 * format + version. These are numbers for the trial: they are not registered at IANA yet, and
// nobody else had one of 100000 to 109999 on 2026-12-31.
CBOR_DEFINE_TYPE(typed::records::error, 100102);
CBOR_DEFINE_TYPE(typed::records::file, 100202);
CBOR_DEFINE_TYPE(typed::records::usage, 100302);
CBOR_DEFINE_TYPE(typed::records::mount, 100403);
CBOR_DEFINE_TYPE(typed::records::process, 100504);
CBOR_DEFINE_TYPE(typed::records::membership, 100602);
CBOR_DEFINE_TYPE(typed::records::login, 100702);
CBOR_DEFINE_TYPE(typed::records::system, 100802);
CBOR_DEFINE_TYPE(typed::records::variable, 100904);
CBOR_DEFINE_TYPE(typed::records::count_of_records, 101002);
CBOR_DEFINE_TYPE(typed::records::count_of_a_file, 101102);
CBOR_DEFINE_TYPE(typed::records::time, 101202);
CBOR_DEFINE_TYPE(typed::records::memory, 101302);
CBOR_DEFINE_TYPE(typed::records::load, 101403);
CBOR_DEFINE_TYPE(typed::records::digest, 101503);
CBOR_DEFINE_TYPE(typed::records::commit, 101602);
CBOR_DEFINE_TYPE(typed::records::change, 101702);
CBOR_DEFINE_TYPE(typed::records::socket, 101803);
CBOR_DEFINE_TYPE(typed::records::activity, 103502);
CBOR_DEFINE_TYPE(typed::records::kernel_module, 103602);
CBOR_DEFINE_TYPE(typed::records::pci_device, 103702);
CBOR_DEFINE_TYPE(typed::records::usb_device, 103802);
CBOR_DEFINE_TYPE(typed::records::open_file, 103904);
CBOR_DEFINE_TYPE(typed::records::line_of_a_text, 104003);
CBOR_DEFINE_TYPE(typed::records::rules_of_a_program, 104501);
// Parts of a record, and the record with free fields.
CBOR_DEFINE_TYPE(typed::records::thread, cbor::optional_tag{104101});
CBOR_DEFINE_TYPE(typed::records::owner_of_a_socket, cbor::optional_tag{104201});
CBOR_DEFINE_TYPE(typed::free_record, 104301);
CBOR_DEFINE_TYPE(typed::shape_of_free_records, 104701);
CBOR_DEFINE_TYPE(typed::item_on_the_wire, 104401);

namespace typed
{

/// Every record with a struct of its own.
using every_record = std::tuple<
    records::error, records::file, records::usage, records::mount, records::process, records::membership,
    records::login, records::system, records::variable, records::count_of_records, records::count_of_a_file,
    records::time, records::memory, records::load, records::digest, records::commit, records::change, records::socket,
    records::activity, records::kernel_module, records::pci_device, records::usb_device, records::open_file,
    records::line_of_a_text, records::rules_of_a_program>;

} // namespace typed

#endif
