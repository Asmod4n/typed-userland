// lspci: every device of the PCI bus, from /sys/bus/pci.
#include "hardware.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void list_the_devices(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const names_of_hardware known{"pci.ids"};
    for (const std::filesystem::path &device : devices_of(SYSTEM_ROOT "/sys/bus/pci/devices")) {
        const std::optional<std::uint32_t> vendor = number_of_an_attribute(device, "vendor");
        const std::optional<std::uint32_t> number = number_of_an_attribute(device, "device");
        // A device can go in between.
        if (!vendor || !number)
            continue;
        const names_of_hardware::names names = known.of(*vendor, *number);
        const auto name_from = [](std::optional<std::string_view> name) {
            return name.transform(text_in_utf_8);
        };
        std::error_code has_none;
        const std::filesystem::path driver = std::filesystem::read_symlink(device / "driver", has_none);
        output.write_record(records::pci_device{
            .slot = device.filename().string(),
            .vendor_id = *vendor,
            .device_id = *number,
            .class_id = number_of_an_attribute(device, "class").value_or(0),
            .revision = number_of_an_attribute(device, "revision").value_or(0),
            .subsystem_vendor_id = fixed(number_of_an_attribute(device, "subsystem_vendor")),
            .subsystem_device_id = fixed(number_of_an_attribute(device, "subsystem_device")),
            .vendor = name_from(names.vendor),
            .device = name_from(names.device),
            .driver = has_none ? std::nullopt : std::optional{driver.filename().string()}});
    }
}

} // namespace

int typed::tools::lspci(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, list_the_devices);
}
