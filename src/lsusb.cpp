// lsusb: every device of the USB bus, from /sys/bus/usb.
#include "hardware.hpp"
#include "tools.hpp"

namespace
{

using namespace typed;

void list_the_devices(const arguments &given, record_writer &output)
{
    take_no_arguments(given);
    const names_of_hardware known{"usb.ids"};
    for (const std::filesystem::path &device : devices_of(SYSTEM_ROOT "/sys/bus/usb/devices")) {
        const std::optional<std::uint32_t> vendor = number_of_an_attribute(device, "idVendor");
        const std::optional<std::uint32_t> product = number_of_an_attribute(device, "idProduct");
        // The same folder has the interfaces of each device, and those have no such number.
        if (!vendor || !product)
            continue;
        const auto decimal = [&device](std::string_view name) {
            return number_from<std::uint32_t>(attribute_in(device, name).value_or("")).value_or(0);
        };
        const std::optional<std::string> manufacturer = attribute_in(device, "manufacturer");
        const std::optional<std::string> name = attribute_in(device, "product");
        const std::optional<std::string> serial = attribute_in(device, "serial");
        const names_of_hardware::names names = known.of(*vendor, *product);
        output.write_record(records::usb_device{
            .port = device.filename().string(),
            .bus = decimal("busnum"),
            .number = decimal("devnum"),
            .vendor_id = *vendor,
            .product_id = *product,
            .class_id = number_of_an_attribute(device, "bDeviceClass").value_or(0),
            .manufacturer = manufacturer.transform(text_in_utf_8),
            .product = name.transform(text_in_utf_8),
            .serial = serial.transform(text_in_utf_8),
            .vendor_name = names.vendor.transform(text_in_utf_8),
            .product_name = names.device.transform(text_in_utf_8),
            .megabits_per_second = fixed(number_from<double>(attribute_in(device, "speed").value_or("")))});
    }
}

} // namespace

int typed::tools::lsusb(const call &from)
{
    return run(from.given.empty() ? role::source : role::original, from, list_the_devices);
}
