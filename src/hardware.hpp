// What the system knows about devices: small files under /sys, and the lists pci.ids and usb.ids with the
// names.
#ifndef TYPED_HARDWARE_HPP
#define TYPED_HARDWARE_HPP

#include "files.hpp"
#include "proc.hpp"

namespace typed
{

/// The text of one attribute without the end of its line, or nothing where the device has none.
[[nodiscard]] inline std::optional<std::string> attribute_in(const std::filesystem::path &device,
                                                             std::string_view name)
{
    std::optional<std::string> text = text_in(device / name);
    if (text && text->ends_with('\n'))
        text->pop_back();
    return text && !text->empty() ? text : std::nullopt;
}

/// An attribute that is a number of base 16, with or without `0x`.
[[nodiscard]] inline std::optional<std::uint32_t> number_of_an_attribute(const std::filesystem::path &device,
                                                                         std::string_view name)
{
    const std::string text = attribute_in(device, name).value_or("");
    std::string_view digits{text};
    if (digits.starts_with("0x"))
        digits.remove_prefix(2);
    constexpr int base = 16;
    return number_from<std::uint32_t>(digits, base);
}

/// The names in a list of the hwdata project. A vendor is a line `8086  Intel`, and each of its devices is a
/// line behind it that starts with a tab.
class names_of_hardware
{
  public:
    explicit names_of_hardware(std::string_view file)
    {
        for (const std::string_view folder : {SYSTEM_ROOT "/usr/share/misc", SYSTEM_ROOT "/usr/share/hwdata"})
            if (list_.empty())
                list_ = text_in(std::filesystem::path{folder} / file).value_or("");
    }

    struct names {
        std::optional<std::string_view> vendor;
        std::optional<std::string_view> device;
    };

    [[nodiscard]] names of(std::uint32_t vendor, std::uint32_t device) const
    {
        const std::string head_of_the_vendor = std::format("{:04x}  ", vendor);
        const std::string head_of_the_device = std::format("\t{:04x}  ", device);
        names found;
        for (const auto part : list_ | std::views::split('\n')) {
            const std::string_view entry{part};
            if (!found.vendor) {
                if (entry.starts_with(head_of_the_vendor))
                    found.vendor = entry.substr(head_of_the_vendor.size());
            } else if (entry.starts_with(head_of_the_device)) {
                found.device = entry.substr(head_of_the_device.size());
                break;
            } else if (!entry.starts_with('\t') && !entry.starts_with('#')) {
                break;
            }
        }
        return found;
    }

  private:
    std::string list_;
};

/// The folders of a bus in the order of their names, or none where the system has no such bus.
[[nodiscard]] inline std::vector<std::filesystem::path> devices_of(const std::filesystem::path &bus)
{
    std::vector<std::filesystem::path> found;
    std::error_code is_missing;
    for (const std::filesystem::directory_entry &each : std::filesystem::directory_iterator{bus, is_missing})
        found.push_back(each.path());
    std::ranges::sort(found);
    return found;
}

} // namespace typed

#endif
