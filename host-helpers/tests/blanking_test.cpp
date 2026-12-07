/**
 * @file host-helpers/tests/blanking_test.cpp
 * @brief Unit tests for Phase 4's rules: the blanking and lock decisions, the blanked layout, the local-user rule and
 *        the lock's filters.
 */
// lib includes
#include <gtest/gtest.h>

// local includes
#include "tessera/blanking.h"
#include "tessera/input_lock.h"

using namespace std::chrono_literals;
using namespace tessera;

namespace {

  display::path_t make_path(int display, std::int32_t x, std::int32_t y = 0) {
    display::path_t p;
    p.adapter_path = "adapter";
    p.source_adapter_path = p.adapter_path;
    p.source_id = static_cast<std::uint32_t>(display);
    p.target_id = 100 + static_cast<std::uint32_t>(display);
    p.gdi_name = "\\\\.\\DISPLAY" + std::to_string(display);
    p.width = 1920;
    p.height = 1080;
    p.position_x = x;
    p.position_y = y;
    return p;
  }

  constexpr std::uint32_t vk_lcontrol = 0xA2;
  constexpr std::uint32_t vk_rmenu = 0xA5;
  constexpr std::uint32_t vk_lshift = 0xA0;
  constexpr std::uint32_t vk_f12 = 0x7B;
  constexpr std::uint32_t vk_a = 0x41;

}  // namespace

TEST(Blanking, ParsesSettingsAndFlags) {
  EXPECT_EQ(blanking::parse_setting("off"), blanking::setting_e::off);
  EXPECT_EQ(blanking::parse_setting("on"), blanking::setting_e::on);
  EXPECT_EQ(blanking::parse_setting("never"), blanking::setting_e::never);
  EXPECT_FALSE(blanking::parse_setting("yes").has_value());
  EXPECT_FALSE(blanking::parse_setting("").has_value());

  EXPECT_EQ(blanking::parse_flag("1"), true);
  EXPECT_EQ(blanking::parse_flag("0"), false);
  EXPECT_FALSE(blanking::parse_flag("").has_value());
  EXPECT_FALSE(blanking::parse_flag("true").has_value());
}

TEST(Blanking, ClientChoiceThenHostSetting) {
  using blanking::setting_e;

  // The client's choice wins over `off` and `on`
  EXPECT_TRUE(blanking::decide(true, setting_e::off, false).active());
  EXPECT_FALSE(blanking::decide(false, setting_e::on, false).wanted);
  // Clients that don't say get the host's setting
  EXPECT_FALSE(blanking::decide(std::nullopt, setting_e::off, false).wanted);
  EXPECT_TRUE(blanking::decide(std::nullopt, setting_e::on, false).active());
  EXPECT_FALSE(blanking::decide(std::nullopt, setting_e::never, false).wanted);

  // `never` refuses even a client that asks
  const auto never = blanking::decide(true, setting_e::never, false);
  EXPECT_TRUE(never.wanted);
  EXPECT_FALSE(never.active());
  EXPECT_EQ(never.reply(), "not-allowed");

  // Not while someone uses the PC
  const auto busy = blanking::decide(true, setting_e::off, true);
  EXPECT_FALSE(busy.active());
  EXPECT_EQ(busy.reply(), "local-user");

  EXPECT_EQ(blanking::decide(true, setting_e::off, false).reply(), "on");
  EXPECT_EQ(blanking::decide(false, setting_e::off, true).reply(), "off");
}

TEST(Blanking, RefusalTokens) {
  EXPECT_EQ(blanking::refusal_token(blanking::refusal_e::none), "");
  EXPECT_EQ(blanking::refusal_token(blanking::refusal_e::no_output), "no-output");
  EXPECT_EQ(blanking::refusal_token(blanking::refusal_e::virtual_hid), "virtual-hid");
  EXPECT_EQ(blanking::refusal_token(blanking::refusal_e::failed), "failed");
  EXPECT_EQ(blanking::refusal_token(blanking::refusal_e::joined), "joined");
  blanking::decision_t decision {true, blanking::refusal_e::no_output};
  EXPECT_EQ(decision.reply(), "no-output");
}

TEST(Blanking, LayoutKeepsOnlyTheStreamedDisplays) {
  // Two physical monitors, the virtual displays made primary (stream 0 at the origin)
  display::topology_t wanted;
  wanted.paths = {make_path(1, -3840), make_path(2, -1920), make_path(3, 0), make_path(4, 1920)};
  const auto blanked = blanking::blanked_layout(wanted, {"\\\\.\\DISPLAY3", "\\\\.\\DISPLAY4"});
  ASSERT_TRUE(blanked);
  ASSERT_EQ(blanked->paths.size(), 2u);
  EXPECT_EQ(blanked->paths[0].gdi_name, "\\\\.\\DISPLAY3");
  EXPECT_EQ(blanked->paths[0].position_x, 0);
  EXPECT_EQ(blanked->paths[1].position_x, 1920);
}

TEST(Blanking, LayoutMovesTheFirstStreamedDisplayToTheOrigin) {
  // The physical primary goes off; stream 0's display becomes the primary, the others keep their places around it
  display::topology_t wanted;
  wanted.paths = {make_path(1, 0), make_path(2, 1920, 100), make_path(3, 3840, 100)};
  const auto blanked = blanking::blanked_layout(wanted, {"\\\\.\\DISPLAY3", "\\\\.\\DISPLAY2"});
  ASSERT_TRUE(blanked);
  ASSERT_EQ(blanked->paths.size(), 2u);
  EXPECT_EQ(blanked->paths[0].gdi_name, "\\\\.\\DISPLAY2");
  EXPECT_EQ(blanked->paths[0].position_x, -1920);
  EXPECT_EQ(blanked->paths[0].position_y, 0);
  EXPECT_EQ(blanked->paths[1].position_x, 0);
  EXPECT_EQ(blanked->paths[1].position_y, 0);
  EXPECT_TRUE(blanked->paths[1].is_primary());
}

TEST(Blanking, LayoutRefusesNoOutput) {
  display::topology_t wanted;
  wanted.paths = {make_path(1, 0)};
  EXPECT_FALSE(blanking::blanked_layout(wanted, {"\\\\.\\DISPLAY9"}));
  EXPECT_FALSE(blanking::blanked_layout(wanted, {}));
}

TEST(Blanking, WatchNoticesMonitorsWindowsTurnedOn) {
  // The session applied its two virtual displays (targets 101, 102) with the physical monitor (100) off
  display::topology_t applied;
  applied.paths = {make_path(1, 0), make_path(2, 1920)};

  // As applied, or with Windows' own positions and new GDI names: held
  EXPECT_EQ(blanking::check_blanked(applied, applied), blanking::watch_e::held);
  display::topology_t moved = applied;
  moved.paths[0].gdi_name = "\\\\.\\DISPLAY42";
  moved.paths[1].position_x = 3840;
  EXPECT_EQ(blanking::check_blanked(applied, moved), blanking::watch_e::held);

  // Windows turned the physical monitor on again (its saved layout for these monitors): reblank
  display::topology_t woken = applied;
  woken.paths.push_back(make_path(0, -1920));
  EXPECT_EQ(blanking::check_blanked(applied, woken), blanking::watch_e::reblank);

  // The emergency hotkey or recover.exe restored the old layout: the virtual displays are inactive; released
  display::topology_t restored;
  restored.paths = {make_path(0, 0)};
  EXPECT_EQ(blanking::check_blanked(applied, restored), blanking::watch_e::released);
  // Also when only one of the session's displays went
  display::topology_t partly = woken;
  partly.paths.erase(partly.paths.begin() + 1);
  EXPECT_EQ(blanking::check_blanked(applied, partly), blanking::watch_e::released);

  // Same target number on another adapter is another display
  display::topology_t other = applied;
  other.paths.push_back(make_path(1, -1920));
  other.paths.back().adapter_path = "other adapter";
  EXPECT_EQ(blanking::check_blanked(applied, other), blanking::watch_e::reblank);
}

TEST(InputLock, LocalUser) {
  constexpr auto window = input_lock::default_local_user_window;
  EXPECT_TRUE(input_lock::local_user_active(std::chrono::milliseconds(4min), false, window));
  EXPECT_FALSE(input_lock::local_user_active(std::chrono::milliseconds(5min), false, window));
  EXPECT_FALSE(input_lock::local_user_active(std::nullopt, false, window));
  // Win+L skips the wait
  EXPECT_FALSE(input_lock::local_user_active(10ms, true, window));
  EXPECT_TRUE(input_lock::local_user_active(std::chrono::milliseconds(9min), false, 10min));
}

TEST(InputLock, PhysicalDevices) {
  EXPECT_TRUE(input_lock::is_physical_input(true, R"(\\?\HID#VID_046D&PID_C52B&MI_00#7&2a2f1e3&0&0000#{884b96c3-56ef-11d1-bc8c-00a0c91405dd})"));
  EXPECT_TRUE(input_lock::is_physical_input(true, ""));
  // Injected input has no device
  EXPECT_FALSE(input_lock::is_physical_input(false, ""));
  // The host's own virtual keyboard and mouse
  EXPECT_FALSE(input_lock::is_physical_input(true, R"(\\?\HID#VID_1209&PID_0002#1&2d595ca7&0&0000#{884b96c3-56ef-11d1-bc8c-00a0c91405dd})"));
  EXPECT_FALSE(input_lock::is_physical_input(true, R"(\\?\hid#vid_1209&pid_0003#1&abc#{378de44c-56ef-11d1-bc8c-00a0c91405dd})"));
  // Another pid.codes device isn't the host's
  EXPECT_TRUE(input_lock::is_physical_input(true, R"(\\?\HID#VID_1209&PID_2301#1&abc#{884b96c3-56ef-11d1-bc8c-00a0c91405dd})"));
}

TEST(InputLock, KeyboardFilter) {
  input_lock::modifiers_t held;
  // The client's input passes, physical input is dropped
  EXPECT_EQ(input_lock::filter_key(held, vk_a, true, true), input_lock::key_verdict_e::pass);
  EXPECT_EQ(input_lock::filter_key(held, vk_a, true, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_f12, true, false), input_lock::key_verdict_e::drop);

  // Injected modifiers don't count towards the emergency combination
  EXPECT_EQ(input_lock::filter_key(held, vk_lcontrol, true, true), input_lock::key_verdict_e::pass);
  EXPECT_FALSE(held.ctrl);

  // Physical Ctrl+Alt+Shift+F12 ends the lock; the modifiers themselves are dropped
  EXPECT_EQ(input_lock::filter_key(held, vk_lcontrol, true, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_rmenu, true, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_f12, true, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_lshift, true, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_f12, true, false), input_lock::key_verdict_e::unlock);
  // Not on key up, and not once a modifier is released
  EXPECT_EQ(input_lock::filter_key(held, vk_f12, false, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_rmenu, false, false), input_lock::key_verdict_e::drop);
  EXPECT_EQ(input_lock::filter_key(held, vk_f12, true, false), input_lock::key_verdict_e::drop);
}

TEST(InputLock, MouseFilter) {
  EXPECT_TRUE(input_lock::mouse_passes(true));
  EXPECT_FALSE(input_lock::mouse_passes(false));
}

TEST(InputLock, VirtualDeviceTrees) {
  // A ViGEmBus pad: the XInput HID child, the pad, then the bus
  EXPECT_TRUE(input_lock::is_virtual_device_tree({R"(HID\VID_045E&PID_028E&IG_00\3&1)", R"(USB\VID_045E&PID_028E\1)", R"(ROOT\SYSTEM\0001)", R"(Nefarius\ViGEmBus\Gen1)"}));
  // libvirtualhid's gamepad and its root device
  EXPECT_TRUE(input_lock::is_virtual_device_tree({R"(HID\VID_054C&PID_09CC\1)", R"(ROOT\LIBVIRTUALHID\0000)"}));
  EXPECT_TRUE(input_lock::is_virtual_device_tree({R"(SWD\LIBVIRTUALHID_XBOX360\1)"}));
  EXPECT_TRUE(input_lock::is_virtual_device_tree({R"(HID\VID_1209&PID_0003\1)"}));
  // A real pad: same IDs as the emulated one, but on a USB hub
  EXPECT_FALSE(input_lock::is_virtual_device_tree({R"(HID\VID_054C&PID_09CC&MI_03\7&1)", R"(USB\VID_054C&PID_09CC\5&2)", R"(USB\ROOT_HUB30\4&1)", R"(PCI\VEN_8086&DEV_A36D\3&1)"}));
  EXPECT_FALSE(input_lock::is_virtual_device_tree({}));
}

TEST(InputLock, InstanceIdFromInterfacePath) {
  EXPECT_EQ(input_lock::instance_id_from_interface(R"(\\?\HID#VID_045E&PID_02FF&IG_00#3&2b3a3f0&0&0000#{4d1e55b2-f16f-11cf-88cb-001111000030})"),
            R"(HID\VID_045E&PID_02FF&IG_00\3&2b3a3f0&0&0000)");
  EXPECT_EQ(input_lock::instance_id_from_interface(R"(\??\HID#VID_054C&PID_09CC&MI_03#7&1#{4d1e55b2-f16f-11cf-88cb-001111000030})"),
            R"(HID\VID_054C&PID_09CC&MI_03\7&1)");
  EXPECT_EQ(input_lock::instance_id_from_interface("HID#VID_054C#1#{x}"), "");
  EXPECT_EQ(input_lock::instance_id_from_interface(R"(\\?\HID#VID_054C#1)"), "");
  EXPECT_EQ(input_lock::instance_id_from_interface(""), "");
}

TEST(InputLock, ControllerUse) {
  std::vector<double> baseline;
  // The first report sets the baseline; a resting pad doesn't count
  EXPECT_FALSE(input_lock::controller_used(baseline, {{0.5, 0.5, 0.0}, 0, true}));
  EXPECT_EQ(baseline.size(), 3u);
  // Noise and drift within the dead zone
  EXPECT_FALSE(input_lock::controller_used(baseline, {{0.55, 0.45, 0.1}, 0, true}));
  EXPECT_FALSE(input_lock::controller_used(baseline, {{0.65, 0.5, 0.0}, 0, true}));
  // A stick pushed
  EXPECT_TRUE(input_lock::controller_used(baseline, {{0.95, 0.5, 0.0}, 0, true}));
  EXPECT_DOUBLE_EQ(baseline[0], 0.95);
  // Held there: not new use
  EXPECT_FALSE(input_lock::controller_used(baseline, {{0.95, 0.5, 0.0}, 0, true}));
  // Let go
  EXPECT_TRUE(input_lock::controller_used(baseline, {{0.5, 0.5, 0.0}, 0, true}));
  // A button or the d-pad always counts
  EXPECT_TRUE(input_lock::controller_used(baseline, {{0.5, 0.5, 0.0}, 1, true}));
  EXPECT_TRUE(input_lock::controller_used(baseline, {{0.5, 0.5, 0.0}, 0, false}));
  // A pad with only buttons
  std::vector<double> none;
  EXPECT_FALSE(input_lock::controller_used(none, {{}, 0, true}));
  EXPECT_TRUE(input_lock::controller_used(none, {{}, 2, true}));
}
