// cat file...: one record for each line of each file. With no file it is the original, which passes bytes.
#include "files.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

/// The other fields of the record and the tags stand in the same item, and a reader takes no larger one.
constexpr std::size_t greatest_size_of_a_line = greatest_size_of_an_item - size_of_a_read;

class line_reader
{
  public:
    explicit line_reader(record_writer &output) : output_{output} {}

    void write(const std::string &path)
    {
        std::ifstream file = opened(path);
        for (std::uint64_t number = 1; file.peek() != std::ifstream::traits_type::eof(); ++number) {
            file.getline(buffer_.data(), std::ssize(buffer_));
            // The stream counts the end of the line too, where there is one. Without one, eof() is set.
            const std::streamsize size = file.eof() ? file.gcount() : file.gcount() - 1;
            if (file.fail() && !file.bad())
                throw std::system_error{std::make_error_code(std::errc::value_too_large), path};
            if (file.bad())
                break;
            output_.write_record(records::line_of_a_file{
                .path = bytes_of(path),
                .number = number,
                .text = text_in_utf_8(std::string_view{buffer_ | std::views::take(size)})});
        }
        if (file.bad())
            throw std::system_error{std::make_error_code(std::errc::io_error), path};
    }

  private:
    record_writer &output_;
    // getline writes a zero behind the line.
    std::vector<char> buffer_ = std::vector<char>(greatest_size_of_a_line + 1);
};

void give_every_line(const arguments &given, record_writer &output)
{
    line_reader reader{output};
    for_each_file("cat", given, [&reader](const std::string &path) { reader.write(path); });
}

} // namespace

int typed::tools::cat(const call &from)
{
    return run(from.given.empty() ? role::original : role::source, from, give_every_line);
}
