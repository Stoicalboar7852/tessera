/**
 * @file src/tessera/display_group.cpp
 * @brief [fork] Tessera: one client's virtual displays.
 */
// platform includes
#ifndef NOMINMAX
  #define NOMINMAX
#endif
#ifndef WIN32_LEAN_AND_MEAN
  #define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <dxgi1_6.h>

// standard includes
#include <algorithm>
#include <chrono>
#include <climits>
#include <optional>
#include <thread>
#include <tuple>

// local includes
#include "display_group.h"
#include "src/logging.h"
#include "tessera/display_groups.h"
#include "tessera/vdd_client.h"
#include "tessera/win32.h"

using namespace std::literals;

namespace tessera::host {

  namespace {
    constexpr auto wait_timeout = 10s;

    /// The GPU the displays render on: Sunshine's adapter_name if set, else the high-performance GPU.
    std::optional<LUID> render_adapter(const std::string &name) {
      IDXGIFactory6 *factory = nullptr;
      if (FAILED(CreateDXGIFactory1(__uuidof(IDXGIFactory6), reinterpret_cast<void **>(&factory)))) {
        return std::nullopt;
      }
      std::optional<LUID> luid;
      IDXGIAdapter1 *adapter = nullptr;
      if (name.empty()) {
        if (SUCCEEDED(factory->EnumAdapterByGpuPreference(0, DXGI_GPU_PREFERENCE_HIGH_PERFORMANCE, __uuidof(IDXGIAdapter1), reinterpret_cast<void **>(&adapter)))) {
          DXGI_ADAPTER_DESC1 desc {};
          if (SUCCEEDED(adapter->GetDesc1(&desc))) {
            luid = desc.AdapterLuid;
          }
          adapter->Release();
        }
      } else {
        const auto wanted = win32::to_wide(name);
        for (UINT i = 0; !luid && factory->EnumAdapters1(i, &adapter) != DXGI_ERROR_NOT_FOUND; ++i) {
          DXGI_ADAPTER_DESC1 desc {};
          if (SUCCEEDED(adapter->GetDesc1(&desc)) && wanted == desc.Description) {
            luid = desc.AdapterLuid;
          }
          adapter->Release();
        }
      }
      factory->Release();
      return luid;
    }

    /// \\.\DISPLAYn of an active target, or nullopt if it isn't active.
    std::optional<std::string> active_gdi_name(const LUID &adapter, std::uint32_t target_id) {
      std::vector<DISPLAYCONFIG_PATH_INFO> paths;
      std::vector<DISPLAYCONFIG_MODE_INFO> modes;
      LONG status;
      do {
        UINT32 path_count = 0;
        UINT32 mode_count = 0;
        if (GetDisplayConfigBufferSizes(QDC_ONLY_ACTIVE_PATHS, &path_count, &mode_count) != ERROR_SUCCESS) {
          return std::nullopt;
        }
        paths.resize(path_count);
        modes.resize(mode_count);
        status = QueryDisplayConfig(QDC_ONLY_ACTIVE_PATHS, &path_count, paths.data(), &mode_count, modes.data(), nullptr);
        paths.resize(path_count);
      } while (status == ERROR_INSUFFICIENT_BUFFER);
      if (status != ERROR_SUCCESS) {
        return std::nullopt;
      }
      for (const auto &path : paths) {
        if (path.targetInfo.adapterId.LowPart != adapter.LowPart || path.targetInfo.adapterId.HighPart != adapter.HighPart || path.targetInfo.id != target_id) {
          continue;
        }
        DISPLAYCONFIG_SOURCE_DEVICE_NAME source {};
        source.header.type = DISPLAYCONFIG_DEVICE_INFO_GET_SOURCE_NAME;
        source.header.size = sizeof(source);
        source.header.adapterId = path.sourceInfo.adapterId;
        source.header.id = path.sourceInfo.id;
        if (DisplayConfigGetDeviceInfo(&source.header) == ERROR_SUCCESS) {
          return win32::to_utf8(source.viewGdiDeviceName);
        }
      }
      return std::nullopt;
    }

  }  // namespace

  struct display_group_t::impl_t {
    std::optional<vdd::vdd_client_t> vdd;
    std::vector<vdd::added_monitor_t> added;
    bool removed = false;
  };

  display_group_t::display_group_t():
      impl_ {std::make_unique<impl_t>()} {
  }

  display_group_t::~display_group_t() {
    remove();
  }

  result_t<std::unique_ptr<display_group_t>> display_group_t::create(const std::vector<multistream::client_display_t> &clients, const options_t &options) {
    std::unique_ptr<display_group_t> group {new display_group_t()};
    auto &impl = *group->impl_;
    group->clients_ = clients;
    group->names_ = groups::display_names(options.label, multistream::layout(clients));

    auto vdd = vdd::vdd_client_t::open();
    if (!vdd) {
      return vdd.error();
    }
    impl.vdd.emplace(std::move(vdd).value());

    if (const auto adapter = render_adapter(options.adapter_name)) {
      if (auto st = impl.vdd->set_render_adapter(*adapter); !st) {
        BOOST_LOG(warning) << "Multistream: couldn't set the render adapter: "sv << st.error().to_string();
      }
    } else {
      BOOST_LOG(warning) << "Multistream: render adapter not found; Windows chooses"sv;
    }

    // All displays in one request (ADR 0006)
    std::vector<vdd::monitor_spec_t> specs;
    for (std::size_t i = 0; i < clients.size(); ++i) {
      const auto &client = clients[i];
      auto monitor_id = multistream::monitor_id(options.client_cert, client.key);
      if (!monitor_id) {
        return monitor_id.error();
      }
      vdd::monitor_spec_t spec;
      std::copy(monitor_id->begin(), monitor_id->end(), spec.id.begin());
      spec.width = client.width;
      spec.height = client.height;
      spec.refresh_numerator = client.refresh.numerator;
      spec.refresh_denominator = client.refresh.denominator;
      spec.hdr = client.hdr;
      std::tie(spec.width_mm, spec.height_mm) = multistream::physical_size_mm(client.width, client.height, client.dpi);
      spec.name = win32::to_wide(group->names_[i]);
      specs.push_back(std::move(spec));
    }
    auto added = impl.vdd->add(specs);
    if (!added) {
      return added.error();
    }
    for (auto &result : added.value()) {
      if (!result) {
        return result.error();  // the destructor removes those already added
      }
      impl.added.push_back(result.value());
    }

    // Wait until Windows has activated them all
    const auto deadline = std::chrono::steady_clock::now() + wait_timeout;
    group->displays_.assign(clients.size(), {});
    while (true) {
      bool all = true;
      for (std::size_t i = 0; i < impl.added.size(); ++i) {
        if (auto name = active_gdi_name(impl.added[i].adapter, impl.added[i].target_id)) {
          group->displays_[i] = std::move(*name);
        } else {
          all = false;
        }
      }
      if (all) {
        break;
      }
      if (std::chrono::steady_clock::now() > deadline) {
        return make_error(tessera_code_e::timeout, "display_group_t::create", "the virtual displays didn't become active");
      }
      std::this_thread::sleep_for(50ms);
    }

    // Their paths, to place them now and to bring them back if something else turns them off
    auto topology = display::capture();
    if (!topology) {
      return topology.error();
    }
    for (const auto &gdi : group->displays_) {
      const auto it = std::ranges::find(topology->paths, gdi, &display::path_t::gdi_name);
      if (it == topology->paths.end()) {
        return make_error(tessera_code_e::not_found, "display_group_t::create", "virtual display " + gdi + " not in the topology");
      }
      group->paths_.push_back(*it);
    }
    return group;
  }

  void display_group_t::remove() {
    auto &impl = *impl_;
    if (impl.removed) {
      return;
    }
    impl.removed = true;

    if (impl.vdd && !impl.added.empty()) {
      std::vector<vdd::monitor_id_t> ids;
      for (const auto &added : impl.added) {
        ids.push_back(added.id);
      }
      if (auto removed = impl.vdd->remove(ids); !removed) {
        BOOST_LOG(error) << "Multistream: removing the virtual displays failed: "sv << removed.error().to_string();
      }
      const auto deadline = std::chrono::steady_clock::now() + wait_timeout;
      while (std::chrono::steady_clock::now() < deadline && std::ranges::any_of(impl.added, [](const vdd::added_monitor_t &a) {
               return active_gdi_name(a.adapter, a.target_id).has_value();
             })) {
        std::this_thread::sleep_for(50ms);
      }
    }
    impl.vdd.reset();  // anything the remove request missed goes with the handle
  }

}  // namespace tessera::host
