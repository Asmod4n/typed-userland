// Every record that these tools make, each with its tag. A program in C++ that includes this file reads the
// output of a tool as the struct: `typed::records::file file; cbor::structs::decode(item, file);`. The keys
// of the map on the wire are the names of the members.
//
// The tag names one format and one version of it. A changed member is a new version: a new struct with the
// next number, and a line in kinds.inc. A record that changed without them does not compile (shapes.hpp).
#ifndef TYPED_RECORDS_HPP
#define TYPED_RECORDS_HPP

#include "record.hpp"

namespace typed
{

/// Says "I am a secret". A number for the trial: it is not registered at IANA yet.
inline constexpr std::uint64_t tag_of_a_secret = 1397048146;

using owned_bytes = std::vector<std::byte>;
/// `TAG(null)`, and the value only where the user asked for it.
using secret = cbor::tagged_item<std::optional<owned_bytes>, tag_of_a_secret>;
using piece = std::variant<owned_bytes, secret>;
/// An argument with a secret in it is the array of its pieces: ['--password=', TAG(null)].
using guarded_text = std::variant<owned_bytes, secret, std::vector<piece>>;

/// An address of IPv4 or of IPv6 as RFC 9164 has it, section 3.1.1. It is what `cbor::ip_address` is on the
/// wire, in a form that `cbor::schema` takes.
inline constexpr std::uint64_t tag_of_version_4 = 52;
inline constexpr std::uint64_t tag_of_version_6 = 54;
inline constexpr std::size_t size_of_version_4 = 4;
inline constexpr std::size_t size_of_version_6 = 16;
using address_of_version_4 = cbor::tagged_item<std::array<std::byte, size_of_version_4>, tag_of_version_4>;
using address_of_version_6 = cbor::tagged_item<std::array<std::byte, size_of_version_6>, tag_of_version_6>;
using ip_address = std::variant<address_of_version_4, address_of_version_6>;

/// A text that nobody has checked for UTF-8 comes as its bytes where it is not.
using text_or_bytes = std::variant<std::string_view, bytes>;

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
    std::string_view type;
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
    std::optional<time_point> modified;
    std::optional<time_point> accessed;
    std::optional<time_point> changed;
    std::optional<time_point> created;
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
    std::optional<std::uint64_t> size;
    std::optional<std::uint64_t> used;
    std::optional<std::uint64_t> available;
    std::optional<std::uint64_t> used_percent;
    std::optional<std::uint64_t> inodes;
    std::optional<std::uint64_t> inodes_used;
    std::optional<std::uint64_t> inodes_available;
    std::optional<std::uint64_t> inodes_used_percent;
};

struct thread {
    std::int64_t id;
    owned_bytes name;
    std::string_view state;
    double cpu_seconds;
};

/// ps and top. The sizes are in bytes. What the kernel shows to the owner and to root only can be absent.
struct process {
    std::int64_t id;
    std::int64_t parent;
    bytes name;
    std::vector<guarded_text> arguments;
    std::optional<owned_bytes> executable;
    std::string_view state;
    std::optional<std::string> user;
    std::optional<std::uint32_t> user_id;
    std::optional<std::string> real_user;
    std::optional<std::uint32_t> real_user_id;
    std::optional<std::string> group;
    std::optional<std::uint32_t> group_id;
    std::optional<std::string> real_group;
    std::optional<std::uint32_t> real_group_id;
    std::optional<std::string> terminal;
    std::optional<std::int64_t> terminal_process_group;
    std::int64_t session;
    std::int64_t process_group;
    std::int64_t threads;
    std::vector<thread> thread_list;
    std::int64_t priority;
    std::int64_t nice;
    std::string_view scheduling;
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
    std::optional<double> cpu_percent;
    std::int64_t resident;
    std::int64_t virtual_size;
    std::optional<std::uint64_t> shared;
    std::optional<std::uint64_t> swapped;
    std::optional<std::uint64_t> locked;
    std::optional<std::uint64_t> resident_limit;
    std::int64_t minor_faults;
    std::int64_t major_faults;
    std::int64_t minor_faults_of_children;
    std::int64_t major_faults_of_children;
    /// Every byte that went through a call to read or write, also from a pipe or a cache.
    std::optional<std::uint64_t> read;
    std::optional<std::uint64_t> written;
    std::optional<std::uint64_t> read_from_devices;
    std::optional<std::uint64_t> written_to_devices;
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
    guarded_text value;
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
    std::optional<std::int64_t> offset_seconds;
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
    std::uint64_t logins;
};

/// sha256sum and its relatives
struct digest {
    bytes path;
    std::string_view algorithm;
    bytes digest;
};

/// git log
struct commit {
    std::string_view commit;
    std::string_view tree;
    std::vector<std::string_view> parents;
    text_or_bytes author;
    text_or_bytes author_email;
    std::optional<time_point> authored;
    text_or_bytes committer;
    text_or_bytes committer_email;
    std::optional<time_point> committed;
    std::vector<text_or_bytes> refs;
    text_or_bytes subject;
    text_or_bytes body;
};

/// git status
struct change {
    bytes path;
    std::optional<bytes> original_path;
    std::string_view staged;
    std::string_view unstaged;
};

struct owner_of_a_socket {
    std::int64_t id;
    bytes name;
};

/// ss
struct socket {
    std::string_view protocol;
    std::string_view state;
    ip_address local;
    std::uint16_t local_port;
    ip_address remote;
    std::uint16_t remote_port;
    std::uint64_t receive_queue;
    std::uint64_t send_queue;
    std::optional<std::string_view> user;
    std::uint32_t user_id;
    std::uint64_t inode;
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
    std::string_view state;
};

/// lspci. The names come from the list pci.ids, where the system has one.
struct pci_device {
    std::string slot;
    std::uint32_t vendor_id;
    std::uint32_t device_id;
    std::uint32_t class_id;
    std::uint32_t revision;
    std::optional<std::uint32_t> subsystem_vendor_id;
    std::optional<std::uint32_t> subsystem_device_id;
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
    std::optional<double> megabits_per_second;
};

/// lsof
struct open_file {
    std::int64_t process;
    bytes process_name;
    std::optional<std::string_view> user;
    std::optional<std::uint32_t> user_id;
    /// `descriptor`, `working folder`, `root folder` or `executable`.
    std::string_view use;
    std::optional<std::uint32_t> descriptor;
    std::optional<bool> reads;
    std::optional<bool> writes;
    /// The path, or what the kernel says for a file with no path, such as `socket:[1234]`.
    bytes target;
};

} // namespace typed::records

// 100000 + 100 * format + version. These are numbers for the trial: they are not registered at IANA yet, and
// nobody else had one of 100000 to 109999 on 2026-12-31.
CBOR_DEFINE_TYPE(typed::records::error, 100101);
CBOR_DEFINE_TYPE(typed::records::file, 100201);
CBOR_DEFINE_TYPE(typed::records::usage, 100301);
CBOR_DEFINE_TYPE(typed::records::mount, 100401);
CBOR_DEFINE_TYPE(typed::records::process, 100502);
CBOR_DEFINE_TYPE(typed::records::membership, 100601);
CBOR_DEFINE_TYPE(typed::records::login, 100701);
CBOR_DEFINE_TYPE(typed::records::system, 100801);
CBOR_DEFINE_TYPE(typed::records::variable, 100902);
CBOR_DEFINE_TYPE(typed::records::count_of_records, 101001);
CBOR_DEFINE_TYPE(typed::records::count_of_a_file, 101101);
CBOR_DEFINE_TYPE(typed::records::time, 101201);
CBOR_DEFINE_TYPE(typed::records::memory, 101301);
CBOR_DEFINE_TYPE(typed::records::load, 101401);
CBOR_DEFINE_TYPE(typed::records::digest, 101502);
CBOR_DEFINE_TYPE(typed::records::commit, 101601);
CBOR_DEFINE_TYPE(typed::records::change, 101701);
CBOR_DEFINE_TYPE(typed::records::socket, 101801);
CBOR_DEFINE_TYPE(typed::records::activity, 103501);
CBOR_DEFINE_TYPE(typed::records::kernel_module, 103601);
CBOR_DEFINE_TYPE(typed::records::pci_device, 103701);
CBOR_DEFINE_TYPE(typed::records::usb_device, 103801);
CBOR_DEFINE_TYPE(typed::records::open_file, 103901);
CBOR_DEFINE_TYPE(typed::records::line_of_a_text, 104002);

#endif
