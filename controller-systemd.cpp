#include "controller-systemd.hpp"
#include <systemd/sd-bus.h>
#include <memory>

namespace controller_systemd {
namespace {
using Bus = std::unique_ptr<sd_bus, decltype(&sd_bus_unref)>;
using Message = std::unique_ptr<sd_bus_message, decltype(&sd_bus_message_unref)>;
constexpr auto manager = "org.freedesktop.systemd1";
constexpr auto manager_path = "/org/freedesktop/systemd1";
// Connect to the partition-local manager's private peer bus, like local
// root systemctl. No host bus mount, additional network API or shell.
Bus connect_manager() {
    sd_bus *raw = nullptr;
    if (sd_bus_new(&raw) < 0) return Bus(nullptr, sd_bus_unref);
    Bus bus(raw, sd_bus_unref);
    if (sd_bus_set_address(raw,"unix:path=/run/systemd/private") < 0 ||
        sd_bus_set_method_call_timeout(raw,700000) < 0 || sd_bus_start(raw) < 0)
        bus.reset();
    return bus;
}
}
bool read_unit(const std::string &unit, UnitProperties &properties) {
    if (!is_unit(unit)) return false;
    // The native helper handles peers serially. Reuse the connection, but
    // drop it after an error so a restarted manager can be reached again.
    static Bus bus(nullptr,sd_bus_unref);
    if (!bus) bus = connect_manager();
    if (!bus) return false;
    sd_bus_message *raw = nullptr;
    int rc = sd_bus_call_method(bus.get(),manager,manager_path,
              "org.freedesktop.systemd1.Manager","GetUnit",nullptr,&raw,"s",unit.c_str());
    Message unit_reply(raw,sd_bus_message_unref);
    const char *path = nullptr;
    if (rc < 0 || sd_bus_message_read(raw,"o",&path) <= 0) { bus.reset(); return false; }
    raw = nullptr;
    rc = sd_bus_call_method(bus.get(),manager,path,"org.freedesktop.DBus.Properties",
              "GetAll",nullptr,&raw,"s","org.freedesktop.systemd1.Service");
    Message reply(raw,sd_bus_message_unref);
    if (rc < 0) { bus.reset(); return false; }
    UnitProperties out;
    if (sd_bus_message_enter_container(raw,'a',"{sv}") <= 0) return false;
    while ((rc = sd_bus_message_enter_container(raw,'e',"sv")) > 0) {
        const char *key = nullptr;
        if (sd_bus_message_read(raw,"s",&key) <= 0) return false;
        if (std::strcmp(key,"ControlGroup") == 0) {
            const char *group = nullptr;
            if (sd_bus_message_enter_container(raw,'v',"s") <= 0 ||
                sd_bus_message_read(raw,"s",&group) <= 0 ||
                sd_bus_message_exit_container(raw) < 0) return false;
            out.group = group;
        } else if (std::strcmp(key,"MemoryMax") == 0 || std::strcmp(key,"CPUWeight") == 0) {
            std::uint64_t value = 0;
            if (sd_bus_message_enter_container(raw,'v',"t") <= 0 ||
                sd_bus_message_read(raw,"t",&value) <= 0 ||
                sd_bus_message_exit_container(raw) < 0) return false;
            if (std::strcmp(key,"MemoryMax") == 0) { out.memory_max = value; out.memory_known = true; }
            else { out.weight = value; out.weight_known = true; }
        } else if (sd_bus_message_skip(raw,"v") < 0) return false;
        if (sd_bus_message_exit_container(raw) < 0) return false;
    }
    if (rc < 0 || sd_bus_message_exit_container(raw) < 0) return false;
    // CPUWeight=idle is represented by 0 by systemd. Effective CPU list
    // comes from cgroupfs, not the configured AllowedCPUs property.
    properties = out;
    return cg_path(out.group);
}
} // namespace controller_systemd
