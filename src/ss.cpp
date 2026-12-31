// ss: every socket of TCP and UDP, from /proc/net (proc_net(5)). The processes of other users are there for
// root only.
#include "files.hpp"
#include "proc.hpp"
#include "tools.hpp"

#include <bit>

namespace
{

using namespace typed;

/// The place of each value in a line.
enum class place : std::uint8_t { local = 1, remote = 2, state = 3, queues = 4, user = 7, inode = 9 };

template <class Number> Number number_of_base(std::string_view digits, int base)
{
    Number number{};
    const char *const end = std::to_address(digits.end());
    const std::from_chars_result read = std::from_chars(std::to_address(digits.begin()), end, number, base);
    if (read.ec != std::errc{} || read.ptr != end)
        throw std::runtime_error{std::format("{:?} in /proc/net is no number", digits)};
    return number;
}
constexpr int hexadecimal = 16;

state_of_a_socket word_for_the_state(std::string_view protocol, std::string_view number)
{
    // The numbers of the kernel (include/net/tcp_states.h). A socket of UDP that waits has the number of
    // a closed one.
    using enum state_of_a_socket;
    constexpr std::array states{unknown, established, syn_sent, syn_received, fin_wait_1, fin_wait_2,  time_wait,
                                closed,  close_wait,  last_ack, listen,       closing,    syn_received};
    const auto found = number_of_base<std::size_t>(number, hexadecimal);
    if (protocol.starts_with("udp") && number == "07")
        return unconnected;
    return found < states.size() ? states.at(found) : states.front();
}

/// The kernel writes each group of 32 bits as a number of this machine, so the bytes of the number are the
/// bytes of the address.
template <class Address> cbor::ip_address address_from(std::string_view digits)
{
    constexpr std::size_t digits_of_a_group = 8;
    Address made{};
    if (digits.size() != 2 * made.content.size())
        throw std::runtime_error{std::format("{:?} in /proc/net is no address", digits)};
    auto to = made.content.begin();
    for (const auto part : digits | std::views::chunk(digits_of_a_group))
        to = std::ranges::copy(std::bit_cast<std::array<std::byte, 4>>(
                                   number_of_base<std::uint32_t>(std::string_view{part}, hexadecimal)),
                               to)
                 .out;
    return cbor::ip_address{made.content};
}

struct end_of_a_connection {
    ip_address where;
    std::uint16_t port{};
};

end_of_a_connection end_from(std::string_view word)
{
    const std::size_t colon = word.find(':');
    if (colon == std::string_view::npos)
        throw std::runtime_error{std::format("{:?} in /proc/net is no address", word)};
    const std::string_view digits = word.substr(0, colon);
    return {.where = fixed(digits.size() == 2 * size_of_version_4 ? address_from<address_of_version_4>(digits)
                                                            : address_from<address_of_version_6>(digits)),
            .port = number_of_base<std::uint16_t>(word.substr(colon + 1), hexadecimal)};
}

struct known_process {
    std::int64_t id;
    std::string name;
};

/// Which processes have which socket. A process that ends in between, or that belongs to another user, is
/// not there.
std::map<std::uint64_t, std::vector<known_process>> processes_of_the_sockets()
{
    constexpr std::string_view head = "socket:[";
    std::map<std::uint64_t, std::vector<known_process>> found;
    for (const std::filesystem::directory_entry &entry : std::filesystem::directory_iterator{"/proc"}) {
        const auto id = number_from<std::int64_t>(entry.path().filename().string());
        if (!id)
            continue;
        const held_folder held{entry.path()};
        if (!held.is_there())
            continue;
        std::optional<std::string> name;
        std::error_code ignored;
        for (std::filesystem::directory_iterator each{folder_with_the_files(held.path()) / "fd", ignored}, end; each != end;
             each.increment(ignored)) {
            std::error_code has_closed;
            const std::string target = std::filesystem::read_symlink(each->path(), has_closed).string();
            if (has_closed || !target.starts_with(head) || !target.ends_with(']'))
                continue;
            if (!name) {
                name = text_in(held.path() / "comm").value_or("");
                if (name->ends_with('\n'))
                    name->pop_back();
            }
            const auto inode = number_from<std::uint64_t>(
                std::string_view{target}.substr(head.size(), target.size() - head.size() - 1));
            if (!inode)
                continue;
            std::vector<known_process> &owners = found[*inode];
            if (owners.empty() || owners.back().id != *id)
                owners.push_back({*id, *name});
        }
    }
    return found;
}

void list_the_sockets(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const std::map<std::uint64_t, std::vector<known_process>> owners = processes_of_the_sockets();
    known_names users{name_of_the_user};
    bool a_file_was_there = false;
    for (const std::string_view protocol : {"tcp", "tcp6", "udp", "udp6"}) {
        const std::optional<std::string> text = text_in(std::filesystem::path{"/proc/net"} / protocol);
        if (!text)
            continue;
        a_file_was_there = true;
        for (const auto part : *text | std::views::split('\n') | std::views::drop(1)) {
            const std::vector<std::string_view> words = words_of(std::string_view{part});
            if (words.empty())
                continue;
            const auto word_at = [&words](place at) { return words.at(std::to_underlying(at)); };
            const end_of_a_connection local = end_from(word_at(place::local));
            const end_of_a_connection remote = end_from(word_at(place::remote));
            const std::string_view queues = word_at(place::queues);
            const std::size_t colon = std::ranges::min(queues.find(':'), queues.size() - 1);
            const auto user_id = number_of_base<std::uint32_t>(word_at(place::user), 10);
            const auto inode = number_of_base<std::uint64_t>(word_at(place::inode), 10);
            const state_of_a_socket state = word_for_the_state(protocol, word_at(place::state));
            const bool is_of_nobody = state == state_of_a_socket::time_wait;
            records::socket made{
                .protocol = protocol.starts_with("tcp") ? protocol_of_a_socket::tcp : protocol_of_a_socket::udp,
                .state = state,
                .local = local.where,
                .local_port = local.port,
                .remote = remote.where,
                .remote_port = remote.port,
                .receive_queue = number_of_base<std::uint64_t>(queues.substr(colon + 1), hexadecimal),
                .send_queue = number_of_base<std::uint64_t>(queues.substr(0, colon), hexadecimal),
                // Nobody owns a connection that only waits for its end, and the kernel writes 0, the number of root.
                .user = is_of_nobody ? std::nullopt : users.of(user_id),
                .user_id = {!is_of_nobody, is_of_nobody ? 0 : user_id},
                .inode = {inode != 0, inode},
                .processes = {}};
            if (const auto known = owners.find(inode); known != owners.end())
                for (const known_process &each : known->second)
                    made.processes.push_back({each.id, bytes_of(each.name)});
            output.write_record(made);
        }
    }
    if (!a_file_was_there)
        throw std::runtime_error{"/proc/net has no sockets"};
}

} // namespace

int typed::tools::ss(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, list_the_sockets);
}
