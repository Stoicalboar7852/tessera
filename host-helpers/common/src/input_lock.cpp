/**
 * @file host-helpers/common/src/input_lock.cpp
 * @brief Phase 4: the local-user rule and the input lock's filters.
 */
// standard includes
#include <algorithm>
#include <array>
#include <cctype>
#include <cmath>
#include <string>

// local includes
#include "tessera/input_lock.h"

namespace tessera::input_lock {

  namespace {
    // Virtual-key codes (winuser.h), so the rules build and test without Windows headers
    constexpr std::uint32_t vk_shift = 0x10;
    constexpr std::uint32_t vk_control = 0x11;
    constexpr std::uint32_t vk_menu = 0x12;
    constexpr std::uint32_t vk_f12 = 0x7B;
    constexpr std::uint32_t vk_lshift = 0xA0;
    constexpr std::uint32_t vk_rshift = 0xA1;
    constexpr std::uint32_t vk_lcontrol = 0xA2;
    constexpr std::uint32_t vk_rcontrol = 0xA3;
    constexpr std::uint32_t vk_lmenu = 0xA4;
    constexpr std::uint32_t vk_rmenu = 0xA5;

    /// libvirtualhid's keyboard and mouse (core/profiles.cpp: vendor 0x1209, products 2 and 3)
    constexpr std::array<std::string_view, 2> virtual_devices {"VID_1209&PID_0002", "VID_1209&PID_0003"};

    std::string upper(std::string_view text) {
      std::string result(text);
      std::ranges::transform(result, result.begin(), [](unsigned char c) {
        return static_cast<char>(std::toupper(c));
      });
      return result;
    }
  }  // namespace

  bool local_user_active(std::optional<std::chrono::milliseconds> since_physical_input, bool console_locked, std::chrono::minutes window) {
    return !console_locked && since_physical_input.has_value() && *since_physical_input < window;
  }

  bool is_physical_input(bool has_device, std::string_view device_name) {
    if (!has_device) {
      return false;
    }
    const auto name = upper(device_name);
    return std::ranges::none_of(virtual_devices, [&name](std::string_view id) {
      return name.find(id) != std::string::npos;
    });
  }

  bool is_virtual_device_tree(const std::vector<std::string> &tree) {
    // ViGEmBus: "Nefarius\ViGEmBus\Gen1"; libvirtualhid: "ROOT\LIBVIRTUALHID", "LIBVIRTUALHID_XBOX360"
    constexpr std::array<std::string_view, 2> buses {"VIGEMBUS", "LIBVIRTUALHID"};
    return std::ranges::any_of(tree, [&buses](const std::string &id) {
      const auto name = upper(id);
      return std::ranges::any_of(buses, [&name](std::string_view bus) {
               return name.find(bus) != std::string::npos;
             }) ||
             std::ranges::any_of(virtual_devices, [&name](std::string_view device) {
               return name.find(device) != std::string::npos;
             });
    });
  }

  std::string instance_id_from_interface(std::string_view interface_path) {
    // "\\?\", or "\??\" as some Windows versions write it
    if (!interface_path.starts_with("\\\\?\\") && !interface_path.starts_with("\\??\\")) {
      return {};
    }
    auto rest = interface_path.substr(4);
    // The interface class GUID ends it
    const auto guid = rest.rfind("#{");
    if (guid == std::string_view::npos || guid == 0) {
      return {};
    }
    std::string id(rest.substr(0, guid));
    std::ranges::replace(id, '#', '\\');
    return id;
  }

  bool controller_used(std::vector<double> &baseline, const controller_report_t &report, double dead_zone) {
    if (baseline.size() != report.axes.size()) {
      baseline = report.axes;
      return report.buttons_down > 0 || !report.hat_neutral;
    }
    bool used = report.buttons_down > 0 || !report.hat_neutral;
    for (std::size_t i = 0; !used && i < report.axes.size(); ++i) {
      used = std::abs(report.axes[i] - baseline[i]) > dead_zone;
    }
    if (used) {
      baseline = report.axes;
    }
    return used;
  }

  key_verdict_e filter_key(modifiers_t &held, std::uint32_t vk, bool down, bool injected) {
    if (injected) {
      return key_verdict_e::pass;
    }
    switch (vk) {
      case vk_control:
      case vk_lcontrol:
      case vk_rcontrol:
        held.ctrl = down;
        break;
      case vk_menu:
      case vk_lmenu:
      case vk_rmenu:
        held.alt = down;
        break;
      case vk_shift:
      case vk_lshift:
      case vk_rshift:
        held.shift = down;
        break;
      case vk_f12:
        if (down && held.ctrl && held.alt && held.shift) {
          return key_verdict_e::unlock;
        }
        break;
      default:
        break;
    }
    return key_verdict_e::drop;
  }

}  // namespace tessera::input_lock
