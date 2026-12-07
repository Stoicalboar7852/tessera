/**
 * @file src/tessera/multistream_host.cpp
 * @brief [fork] Tessera: the host side of multistream (protocol/multistream.md) and, from Phase 5, of several clients
 *        at once (docs/phase-5-design.md).
 */
// standard includes
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <format>
#include <map>
#include <mutex>
#include <tuple>

// lib includes
#include <nlohmann/json.hpp>

// local includes
#include "client_permissions.h"
#include "display_arbiter.h"
#include "local_input.h"
#include "multistream_host.h"
#include "src/display_device.h"
#include "src/config.h"
#include "src/globals.h"
#include "src/logging.h"
#include "src/rtsp.h"
#include "src/stream.h"
#include "src/video.h"
#include "tessera/crypto.h"
#include "tessera/display_topology.h"
#include "tessera/vdd_client.h"

using namespace std::literals;

namespace tessera::host {

  namespace {
    std::optional<std::int64_t> number(std::string_view text) {
      std::int64_t value = 0;
      const auto [end, error] = std::from_chars(text.data(), text.data() + text.size(), value);
      if (error != std::errc {} || end != text.data() + text.size()) {
        return std::nullopt;
      }
      return value;
    }

    /// Streams per session the host allows, stream 0 included.
    std::uint32_t host_max_streams() {
      if (!video::tessera_supports_multistream()) {
        return 1;
      }
      return static_cast<std::uint32_t>(std::clamp(config::tessera.max_streams, 1, TESSERA_MAX_STREAMS));
    }

    /// How long a client's displays stay after a lost connection, so it can resume on them.
    constexpr auto lost_connection_grace = 60s;
    /// A launch whose client hasn't started streaming by then is abandoned (Sunshine drops it after ping_timeout).
    constexpr auto launch_timeout = 30s;
    /// Phase 4: how often a session with the host's monitors off checks that they stay off.
    constexpr auto blank_watch_interval = 2s;

    /// What the host knows about a client between its launch and its departure.
    struct client_state_t {
      std::uint64_t generation = 0;  ///< Its latest launch.
      bool started = false;  ///< That launch started streaming.
      bool returned = false;  ///< That launch was a return within the grace period.
      bool primary = false;
      std::uint32_t streams = 0;  ///< Encoder sessions its streams use or are about to use.
      bool quitting = false;  ///< It quit the app while other clients stream: its session's end is a quit.
      std::string name;  ///< Its pairing name, for the web UI.
    };

    /**
     * Who uses the host, and the clients' displays.
     *
     * Lock order: the RTSP server's session list, then host_mutex. rtsp_stream::session_count() ends stopped sessions,
     * which release their displays, so it must not be called with host_mutex held. Display changes take a second or
     * more and happen with host_mutex held, so arrivals and departures happen one at a time.
     */
    std::mutex host_mutex;
    arbiter::session_arbiter_t arbiter;  ///< Guarded by host_mutex.
    display_arbiter_t displays;  ///< Guarded by host_mutex.
    std::map<std::string, client_state_t, std::less<>> clients;  ///< Guarded by host_mutex.
    std::uint64_t next_generation = 0;  ///< Guarded by host_mutex.

    /// Phase 4: an ordinary primary session turned the host's other monitors off through Sunshine's display settings.
    std::atomic_bool ordinary_blanking {false};
    /// Phase 4: sessions holding the input lock.
    std::atomic_int lock_holders {0};
    /// Phase 4: the monitors-off watch runs.
    std::atomic_bool blank_watch_running {false};

    /// The host setting for a Phase 4 feature ("off" if unreadable).
    blanking::setting_e host_setting(const std::string &value) {
      return blanking::parse_setting(value).value_or(blanking::setting_e::off);
    }

    display_arbiter_t::settings_t display_settings() {
      display_arbiter_t::settings_t settings;
      settings.make_primary = config::tessera.make_primary;
      settings.adapter_name = config::video.adapter_name;
      settings.placement = groups::parse_placement(config::tessera.join_placement).value_or(groups::placement_e::right);
      return settings;
    }

    /// The client's ID: its certificate (paired clients all have one), else the ID it sent.
    std::string client_id_of(std::string_view client_cert, std::string_view unique_id) {
      if (!client_cert.empty()) {
        if (auto hash = crypto::sha256_hex(client_cert)) {
          return hash.value().substr(0, 16);
        }
      }
      return "id:"s + std::string(unique_id);
    }

    std::string client_id_of(const rtsp_stream::launch_session_t &launch_session) {
      return client_id_of(launch_session.client_cert, launch_session.unique_id);
    }

    /// Phase 4: checks every few seconds that the primary's monitors stay off, while they are.
    void watch_blanking() {
      task_pool.pushDelayed([]() {
        bool again;
        {
          std::lock_guard lock {host_mutex};
          again = displays.keep_blanked();
        }
        if (again) {
          watch_blanking();
        } else {
          blank_watch_running.store(false);
        }
      }, blank_watch_interval);
    }

    void start_blank_watch() {
      if (!blank_watch_running.exchange(true)) {
        watch_blanking();
      }
    }

    /// Phase 4: the host's other monitors back after an ordinary primary session (Sunshine's display settings).
    void restore_ordinary_monitors() {
      if (!ordinary_blanking.exchange(false)) {
        return;
      }
      BOOST_LOG(info) << "Tessera: turning the host's monitors back on"sv;
      display_device::revert_configuration();
      // That also turns off what it didn't know about: the joined clients' displays
      std::lock_guard lock {host_mutex};
      displays.host_layout_changed(display_settings());
    }

    /// The client is gone: its displays go. Requires host_mutex. Returns whether it was the primary client.
    bool depart_locked(const std::string &id) {
      const auto *client = arbiter.find(id);
      const bool primary = client && client->role == arbiter::role_e::primary;
      arbiter.quit(id);
      clients.erase(id);
      displays.release(id, display_settings());
      return primary;
    }

    /**
     * @brief The grace period of a client whose connection was lost: if it hasn't returned, it is gone.
     * @param generation Its launch when the connection was lost.
     */
    void schedule_grace_end(const std::string &id, std::uint64_t generation) {
      task_pool.pushDelayed([id, generation]() {
        bool ordinary_primary = false;
        {
          std::lock_guard lock {host_mutex};
          const auto it = clients.find(id);
          const auto *client = arbiter.find(id);
          if (it == clients.end() || it->second.generation != generation || !client || !client->lost) {
            return;  // It returned (or everything was reverted)
          }
          BOOST_LOG(info) << "Tessera: a client didn't return within "sv << std::chrono::duration_cast<std::chrono::seconds>(lost_connection_grace).count() << " s; removing its displays"sv;
          ordinary_primary = client->role == arbiter::role_e::primary && !displays.has(id);
          arbiter.grace_ended(id);
          clients.erase(it);
          displays.release(id, display_settings());
        }
        if (ordinary_primary) {
          restore_ordinary_monitors();
        }
      }, lost_connection_grace);
    }

    /// The launch's client never started streaming: abandon it like a failed launch.
    void schedule_launch_timeout(const std::string &id, std::uint64_t generation) {
      task_pool.pushDelayed([id, generation]() {
        std::unique_lock lock {host_mutex};
        const auto it = clients.find(id);
        if (it == clients.end() || it->second.generation != generation || it->second.started) {
          return;
        }
        BOOST_LOG(info) << "Tessera: a client didn't start streaming after its launch; letting it go"sv;
        if (it->second.returned) {
          arbiter.lost(id);
          it->second.streams = 0;
          schedule_grace_end(id, generation);
        } else {
          depart_locked(id);
        }
      }, std::max<std::chrono::milliseconds>(config::stream.ping_timeout, 10s) + launch_timeout);
    }

    /**
     * @brief The active displays to stream (tessera_display_source = physical), the primary first and the rest left to
     *        right.
     */
    std::vector<std::string> active_displays() {
      const auto topology = display::capture();
      if (!topology) {
        BOOST_LOG(error) << "Multistream: can't read the display topology: "sv << topology.error().to_string();
        return {};
      }
      std::vector<display::path_t> sources;
      for (const auto &path : topology->paths) {
        // Clones share a source; stream each source once
        const bool seen = std::ranges::any_of(sources, [&path](const display::path_t &s) {
          return s.source_adapter_path == path.source_adapter_path && s.source_id == path.source_id;
        });
        if (!seen) {
          sources.push_back(path);
        }
      }
      std::ranges::sort(sources, [](const display::path_t &a, const display::path_t &b) {
        if (a.is_primary() != b.is_primary()) {
          return a.is_primary();
        }
        return std::tie(a.position_x, a.position_y) < std::tie(b.position_x, b.position_y);
      });
      std::vector<std::string> names;
      for (const auto &source : sources) {
        names.push_back(source.gdi_name);
      }
      return names;
    }

    std::string random_ping_payload() {
      std::array<std::uint8_t, 8> raw {};
      if (!crypto::random_bytes(raw.data(), raw.size())) {
        return {};
      }
      return crypto::to_hex(raw.data(), raw.size());  // 16 characters, as Sunshine's own ping payload
    }

    const launch_plan_t *plan_of(const rtsp_stream::launch_session_t &launch_session) {
      return launch_session.tessera.get();
    }

    /// The one display a client without a (usable) display list streams: its launch mode.
    multistream::client_display_t launch_mode_display(const rtsp_stream::launch_session_t &launch_session) {
      multistream::client_display_t display;
      display.key = {'m', 'o', 'd', 'e'};  // One monitor per client: its ID comes from the certificate
      display.width = static_cast<std::uint32_t>(std::max(launch_session.width, 1));
      display.height = static_cast<std::uint32_t>(std::max(launch_session.height, 1));
      display.refresh = {static_cast<std::uint32_t>(std::max(launch_session.fps, 1)) * 1000, 1000};
      display.hdr = launch_session.enable_hdr;
      return display;
    }

    std::string join(const std::vector<std::string> &items, char separator) {
      std::string out;
      for (const auto &item : items) {
        if (!out.empty()) {
          out += separator;
        }
        out += item;
      }
      return out;
    }
  }  // namespace

  void add_serverinfo(boost::property_tree::ptree &tree) {
    tree.put("root."s + TESSERA_SERVERINFO_MULTISTREAM, TESSERA_MULTISTREAM_VERSION);
    tree.put("root."s + TESSERA_SERVERINFO_MAX_STREAMS, std::min<std::uint32_t>(host_max_streams(), static_cast<std::uint32_t>(video::tessera_encoder_sessions())));
  }

  std::optional<std::string> plan_launch(rtsp_stream::launch_session_t &launch_session, std::string_view version, std::string_view displays_arg, std::string_view blank, std::string_view lock) {
    auto plan = std::make_shared<launch_plan_t>();
    launch_session.tessera = plan;

    // Phase 4: the client's choices, else the host's settings
    const auto blank_choice = blanking::parse_flag(blank);
    const auto lock_choice = blanking::parse_flag(lock);
    const auto blank_setting = host_setting(config::tessera.blank_monitors);
    const auto lock_setting = host_setting(config::tessera.lock_input);
    plan->display_list = !displays_arg.empty();
    plan->host_control = blank_choice.has_value() || lock_choice.has_value();
    plan->client_id = client_id_of(launch_session);
    plan->client_name = launch_session.client_name;

    // Phase 5: who arrives, and as what (read before the lock: it logs)
    const bool local_user = local_input::local_user_active();
    std::unique_lock guard {host_mutex};
    const auto arrival = arbiter.arrive(plan->client_id, local_user);
    plan->role = arrival.role;
    plan->join_reason = arrival.reason;
    plan->generation = ++next_generation;
    auto &state = clients[plan->client_id];
    state.generation = plan->generation;
    state.started = false;
    state.returned = arrival.returned;
    state.primary = arrival.role == arbiter::role_e::primary;
    state.streams = 0;
    state.quitting = false;
    state.name = launch_session.client_name;
    const bool joined = arrival.role == arbiter::role_e::joined;
    BOOST_LOG(info) << "Tessera: "sv << (launch_session.client_name.empty() ? "a client"s : launch_session.client_name)
                    << (arrival.returned ? " returns"sv : " arrives"sv) << " as "sv << arbiter::role_token(arrival.role)
                    << (joined ? " ("s + std::string(arbiter::join_reason_token(arrival.reason)) + ')' : ""s)
                    << "; host "sv << arbiter::state_token(arbiter.state(local_user)) << ", "sv << arbiter.desktop_clients() << " client(s)"sv;

    // Phase 4, the primary client only
    plan->blank = blanking::decide(blank_choice, blank_setting, local_user);
    plan->lock = blanking::decide(lock_choice, lock_setting, local_user);
    if (joined) {
      if (plan->blank.wanted) {
        plan->blank.refusal = blanking::refusal_e::joined;
      }
      if (plan->lock.wanted) {
        plan->lock.refusal = blanking::refusal_e::joined;
      }
    }
    if (plan->lock.active() && local_input::virtual_hid_present()) {
      plan->lock.refusal = blanking::refusal_e::virtual_hid;
    }
    if (plan->blank.wanted || plan->lock.wanted) {
      BOOST_LOG(info) << "Tessera: host monitors off: "sv << plan->blank.reply() << ", host input locked: "sv << plan->lock.reply();
    }

    // Phase 5: every client's streams share the encoder (brief §4.5)
    const bool parallel = video::tessera_supports_multistream();
    std::uint32_t in_use = 0;
    for (const auto &[id, other] : clients) {
      if (id != plan->client_id) {
        in_use += other.streams;
      }
    }
    const auto encoders = multistream::encoders_left(static_cast<std::uint32_t>(video::tessera_encoder_sessions()), in_use);
    if (parallel && encoders == 0) {
      BOOST_LOG(warning) << "Tessera: no encoder session left for another client ("sv << in_use << " in use)"sv;
      if (arrival.returned) {
        arbiter.lost(plan->client_id);
        schedule_grace_end(plan->client_id, plan->generation);
      } else {
        depart_locked(plan->client_id);
      }
      launch_session.tessera.reset();
      return "The host's video encoder is busy with the other clients' streams. Try again when one of them has ended."s;
    }

    const auto settle = [&](std::uint32_t streams) {
      clients[plan->client_id].streams = std::max<std::uint32_t>(streams, 1);
      schedule_launch_timeout(plan->client_id, plan->generation);
      return std::nullopt;
    };
    const auto single = [&plan](tessera_reason_e reason) {
      plan->streams.clear();
      plan->reason = reason;
      if (plan->display_list) {
        BOOST_LOG(info) << "Multistream: one stream ("sv << multistream::reason_token(reason) << ')';
      }
    };

    // The client's display list, if any
    std::vector<multistream::client_display_t> requested;
    if (plan->display_list) {
      if (number(version).value_or(0) < 1) {
        single(TESSERA_REASON_INVALID_REQUEST);
      } else if (auto list = multistream::parse_display_list(displays_arg); !list) {
        BOOST_LOG(warning) << "Multistream: invalid display list: "sv << list.error().to_string();
        single(TESSERA_REASON_INVALID_REQUEST);
      } else if (!multistream::matches_mode(list->front(), launch_session.width, launch_session.height, launch_session.fps)) {
        BOOST_LOG(warning) << "Multistream: display 0 doesn't match the launch mode"sv;
        single(TESSERA_REASON_INVALID_REQUEST);
      } else {
        requested = std::move(list).value();
      }
    }
    plan->requested = std::max<std::size_t>(requested.size(), 1);

    multistream::plan_t decision {1, TESSERA_REASON_NONE};
    if (requested.size() > 1) {
      if (!parallel) {
        decision = {1, TESSERA_REASON_UNSUPPORTED};
      } else {
        multistream::limits_t limits;
        limits.host_max = host_max_streams();
        limits.encoder_max = encoders;
        limits.permitted = permissions::multistream_allowed(launch_session.client_cert);
        decision = multistream::plan_streams(requested.size(), limits);
      }
    }

    // tessera_display_source = physical: the host's own monitors, no virtual displays (and no roles for displays)
    if (config::tessera.display_source == "physical") {
      if (decision.streams < 2) {
        single(decision.reason);
        return settle(1);
      }
      auto host_displays = active_displays();
      if (host_displays.size() < decision.streams) {
        decision.streams = static_cast<std::uint32_t>(std::max<std::size_t>(host_displays.size(), 1));
        decision.reason = TESSERA_REASON_HOST_LIMIT;
      }
      if (decision.streams < 2) {
        single(decision.reason);
        return settle(1);
      }
      for (std::uint32_t i = 0; i < decision.streams; ++i) {
        plan->streams.push_back({requested[i], host_displays[i], i > 0 ? random_ping_payload() : ""s});
      }
      plan->reason = decision.reason;
      return settle(decision.streams);
    }

    // Virtual displays: the primary client's when it streams several displays; every joined client's (decision 3)
    std::vector<multistream::client_display_t> monitors;
    if (decision.streams > 1) {
      monitors.assign(requested.begin(), requested.begin() + decision.streams);
    } else if (joined) {
      if (!parallel) {
        // The shared capture thread of a non-parallel encoder shows Sunshine's own display only
        single(TESSERA_REASON_UNSUPPORTED);
        return settle(1);
      }
      monitors = {requested.empty() ? launch_mode_display(launch_session) : requested.front()};
    }
    if (monitors.empty()) {
      // An ordinary primary session, as before Phase 5 (a returning client gives up displays it had)
      displays.release(plan->client_id, display_settings());
      single(decision.reason);
      return settle(1);
    }

    display_arbiter_t::request_t request;
    request.client_id = plan->client_id;
    request.client_name = launch_session.client_name;
    request.client_cert = launch_session.client_cert;
    request.clients = monitors;
    request.primary = !joined;
    request.blank = !joined && plan->blank.active();
    if (auto probe = vdd::vdd_client_t::open(); !probe) {
      BOOST_LOG(warning) << "Multistream: no virtual display driver: "sv << probe.error().to_string();
      single(TESSERA_REASON_NO_DISPLAY_DRIVER);
      return settle(1);
    }
    auto acquired = displays.acquire(request, display_settings());
    if (!acquired) {
      BOOST_LOG(error) << "Multistream: creating the virtual displays failed: "sv << acquired.error().to_string();
      single(TESSERA_REASON_DISPLAY_FAILED);
      return settle(1);
    }
    if (acquired->blanked) {
      start_blank_watch();
    }
    // Phase 4: the reply says how the monitors are (a returning client's displays keep their state)
    if (!joined) {
      if (acquired->blanked) {
        plan->blank.wanted = true;
        plan->blank.refusal = blanking::refusal_e::none;
      } else if (plan->blank.active()) {
        plan->blank.refusal = acquired->blank_refusal;
      }
    }

    for (std::size_t i = 0; i < monitors.size(); ++i) {
      stream_plan_t stream;
      stream.client = monitors[i];
      stream.display = acquired->displays[i];
      if (i > 0) {
        stream.ping_payload = random_ping_payload();
        if (stream.ping_payload.empty()) {
          single(TESSERA_REASON_HOST_LIMIT);
          break;
        }
      }
      plan->streams.push_back(std::move(stream));
    }
    if (!plan->streams.empty()) {
      plan->reason = decision.reason;
      plan->names = acquired->names;
      plan->names.resize(plan->streams.size());
    }
    plan->confined = joined && config::tessera.input_policy == "confined" && !plan->streams.empty();
    BOOST_LOG(info) << "Multistream: "sv << plan->streams.size() << " of "sv << plan->requested << " displays"sv
                    << (plan->reason == TESSERA_REASON_NONE ? ""s : " ("s + std::string(multistream::reason_token(plan->reason)) + ')')
                    << (plan->confined ? ", mouse confined to them"sv : ""sv);
    for (std::size_t i = 0; i < plan->streams.size(); ++i) {
      const auto &s = plan->streams[i];
      BOOST_LOG(info) << "Multistream: stream "sv << i << ": "sv << s.client.width << 'x' << s.client.height << " on "sv << s.display << " ("sv << plan->names[i] << ')';
    }
    return settle(static_cast<std::uint32_t>(std::max<std::size_t>(plan->streams.size(), 1)));
  }

  void abandon_launch(const rtsp_stream::launch_session_t &launch_session) {
    const auto *plan = plan_of(launch_session);
    if (!plan) {
      return;
    }
    std::lock_guard lock {host_mutex};
    const auto it = clients.find(plan->client_id);
    if (it == clients.end() || it->second.generation != plan->generation || it->second.started) {
      return;
    }
    if (it->second.returned) {
      arbiter.lost(plan->client_id);
      it->second.streams = 0;
      schedule_grace_end(plan->client_id, plan->generation);
    } else {
      depart_locked(plan->client_id);
    }
  }

  bool applies_display_settings(const rtsp_stream::launch_session_t &launch_session) {
    const auto *plan = plan_of(launch_session);
    return !plan || (plan->role == arbiter::role_e::primary && plan->streams.empty());
  }

  bool keeps_host_audio(const rtsp_stream::launch_session_t &launch_session) {
    const auto *plan = plan_of(launch_session);
    return plan && plan->role == arbiter::role_e::joined && !config::tessera.join_audio;
  }

  void revert_displays() {
    ordinary_blanking.store(false);  // Sunshine reverts its own display configuration alongside
    lock_holders.store(0);
    local_input::set_locked(false);
    std::lock_guard lock {host_mutex};
    while (!arbiter.clients().empty()) {
      const auto id = arbiter.clients().front().id;  // A copy: quit erases the entry
      arbiter.quit(id);
    }
    clients.clear();
    displays.release_all();
  }

  bool cancel_alone(std::string_view client_cert, std::string_view unique_id) {
    if (client_cert.empty()) {
      return false;
    }
    const auto id = client_id_of(client_cert, unique_id);
    {
      std::lock_guard lock {host_mutex};
      if (std::ranges::none_of(arbiter.clients(), [&id](const arbiter::client_t &client) {
            return client.id != id;
          })) {
        return false;  // No other client: the app quits as it always did
      }
      if (const auto it = clients.find(id); it != clients.end()) {
        it->second.quitting = true;
      }
    }
    BOOST_LOG(info) << "Tessera: a client quit the app while other clients stream; ending only its own stream"sv;
    // Its session ends as a quit (session_ended); not with host_mutex held (lock order)
    rtsp_stream::terminate_sessions_by_cert(client_cert);

    // Without a session (it was waiting to return, or hadn't started streaming) it goes now
    bool ordinary_primary = false;
    {
      std::lock_guard lock {host_mutex};
      if (const auto *client = arbiter.find(id)) {
        ordinary_primary = client->role == arbiter::role_e::primary && !displays.has(id);
        depart_locked(id);
      }
    }
    if (ordinary_primary) {
      restore_ordinary_monitors();
    }
    return true;
  }

  void session_started(const launch_plan_t *plan) {
    if (!plan) {
      return;
    }
    if (plan->lock.active() && lock_holders.fetch_add(1) == 0) {
      local_input::set_locked(true);
    }
    std::lock_guard lock {host_mutex};
    if (const auto it = clients.find(plan->client_id); it != clients.end() && it->second.generation == plan->generation) {
      it->second.started = true;
    }
  }

  void session_ended(const launch_plan_t *plan, bool client_quit) {
    if (!plan) {
      return;
    }
    // Phase 4: the input lock ends with the session that holds it
    if (plan->lock.active()) {
      int holders = lock_holders.load();
      while (holders > 0 && !lock_holders.compare_exchange_weak(holders, holders - 1)) {
      }
      if (holders == 1) {
        local_input::set_locked(false);
      }
    }

    bool ordinary_primary = false;
    {
      std::lock_guard lock {host_mutex};
      const auto it = clients.find(plan->client_id);
      if (it == clients.end() || it->second.generation != plan->generation) {
        return;  // A newer launch of the client took over (or everything was reverted)
      }
      ordinary_primary = plan->role == arbiter::role_e::primary && plan->streams.empty();
      if (client_quit || it->second.quitting) {
        BOOST_LOG(info) << "Tessera: "sv << (plan->client_name.empty() ? "a client"s : plan->client_name) << " ended the stream"sv;
        depart_locked(plan->client_id);
      } else {
        BOOST_LOG(info) << "Tessera: "sv << (plan->client_name.empty() ? "a client"s : plan->client_name) << "'s connection was lost; keeping its displays for "sv
                        << std::chrono::duration_cast<std::chrono::seconds>(lost_connection_grace).count() << " s"sv;
        arbiter.lost(plan->client_id);
        it->second.streams = 0;
        schedule_grace_end(plan->client_id, plan->generation);
        ordinary_primary = false;  // Its monitors come back when its grace ends
      }
    }
    if (ordinary_primary) {
      restore_ordinary_monitors();
    }
  }

  void add_launch_reply(const rtsp_stream::launch_session_t &launch_session, boost::property_tree::ptree &tree) {
    const auto *plan = plan_of(launch_session);
    if (!plan || (!plan->host_control && !plan->display_list)) {
      return;
    }
    if (plan->host_control) {
      tree.put("root."s + TESSERA_LAUNCH_BLANK, std::string(plan->blank.reply()));
      tree.put("root."s + TESSERA_LAUNCH_LOCK, std::string(plan->lock.reply()));
    }
    // Phase 5
    tree.put("root."s + TESSERA_LAUNCH_ROLE, std::string(arbiter::role_token(plan->role)));
    if (plan->role == arbiter::role_e::joined) {
      tree.put("root."s + TESSERA_LAUNCH_JOIN_REASON, std::string(arbiter::join_reason_token(plan->join_reason)));
    }
    if (!plan->names.empty()) {
      tree.put("root."s + TESSERA_LAUNCH_NAMES, join(plan->names, TESSERA_DISPLAY_ENTRY_SEPARATOR));
    }
    if (!plan->display_list) {
      return;
    }
    tree.put("root."s + TESSERA_LAUNCH_STREAMS, stream_count(launch_session));
    if (plan->reason != TESSERA_REASON_NONE) {
      tree.put("root."s + TESSERA_LAUNCH_REASON, std::string(multistream::reason_token(plan->reason)));
    }
  }

  const config::video_t &display_config_for(const config::video_t &configured, const rtsp_stream::launch_session_t &launch_session, config::video_t &storage) {
    const auto *plan = plan_of(launch_session);
    if (!plan || !plan->blank.active() || !plan->streams.empty()) {
      return configured;
    }
    using enum config::video_t::dd_t::config_option_e;
    storage = configured;
    if (configured.dd.configuration_option == disabled) {
      // Only the monitors off: no resolution, refresh rate or HDR changes the host didn't ask for
      storage.dd.resolution_option = config::video_t::dd_t::resolution_option_e::disabled;
      storage.dd.refresh_rate_option = config::video_t::dd_t::refresh_rate_option_e::disabled;
      storage.dd.hdr_option = config::video_t::dd_t::hdr_option_e::disabled;
    }
    storage.dd.configuration_option = ensure_only_display;
    ordinary_blanking.store(true);
    BOOST_LOG(info) << "Tessera: turning the host's other monitors off for this session"sv;
    return storage;
  }

  std::vector<std::string> confined_displays(const launch_plan_t *plan) {
    if (!plan || !plan->confined) {
      return {};
    }
    std::vector<std::string> names;
    for (const auto &stream : plan->streams) {
      names.push_back(stream.display);
    }
    return names;
  }

  std::string status_json() {
    nlohmann::json status;
    const bool local_user = local_input::local_user_active(false);
    std::lock_guard lock {host_mutex};
    status["state"] = std::string(arbiter::state_token(arbiter.state(local_user)));
    status["local_user"] = local_user;
    status["input_policy"] = config::tessera.input_policy;
    status["join_placement"] = config::tessera.join_placement;
    status["join_audio"] = config::tessera.join_audio;
    status["clients"] = nlohmann::json::array();
    const auto groups = displays.groups();
    for (const auto &client : arbiter.clients()) {
      nlohmann::json entry;
      entry["role"] = std::string(arbiter::role_token(client.role));
      entry["reason"] = std::string(arbiter::join_reason_token(client.reason));
      entry["lost"] = client.lost;
      entry["names"] = nlohmann::json::array();
      entry["label"] = "";
      if (const auto it = std::ranges::find(groups, client.id, &display_arbiter_t::group_info_t::client_id); it != groups.end()) {
        entry["label"] = it->label;
        entry["names"] = it->names;
      }
      if (const auto state = clients.find(client.id); state != clients.end()) {
        entry["streams"] = state->second.streams;
        if (entry["label"].get<std::string>().empty()) {
          entry["label"] = state->second.name;  // No displays of its own: its pairing name
        }
      }
      status["clients"].push_back(std::move(entry));
    }
    return status.dump();
  }

  std::size_t stream_count(const rtsp_stream::launch_session_t &launch_session) {
    const auto *plan = plan_of(launch_session);
    return plan && plan->streams.size() > 1 ? plan->streams.size() : 1;
  }

  std::optional<std::string> setup_ping_payload(const rtsp_stream::launch_session_t &launch_session, std::string_view target) {
    // "streamid=video/<i>/0"
    constexpr auto prefix = "streamid=video/"sv;
    const auto at = target.find(prefix);
    if (at == std::string_view::npos) {
      return std::nullopt;
    }
    auto rest = target.substr(at + prefix.size());
    const auto index = number(rest.substr(0, rest.find('/')));
    if (!index || *index == 0) {
      return std::nullopt;
    }
    if (*index < 0 || static_cast<std::size_t>(*index) >= stream_count(launch_session)) {
      return ""s;
    }
    return ping_payload(launch_session, static_cast<int>(*index));
  }

  std::string ping_payload(const rtsp_stream::launch_session_t &launch_session, int stream) {
    const auto *plan = plan_of(launch_session);
    if (!plan || stream < 1 || static_cast<std::size_t>(stream) >= plan->streams.size()) {
      return {};
    }
    return plan->streams[stream].ping_payload;
  }

  bool apply_announce(const rtsp_stream::launch_session_t &launch_session, const std::unordered_map<std::string_view, std::string_view> &args, stream::config_t &config) {
    config.tessera_monitors.clear();
    const auto *plan = plan_of(launch_session);
    if (!plan || plan->streams.empty()) {
      return true;
    }

    // Stream 0 shows the client's primary monitor on the planned display, whatever the client does next (a joined
    // client's one display too)
    config.monitor.tessera_display = plan->streams[0].display;
    config.monitor.tessera_stream = 0;
    if (plan->streams.size() < 2) {
      return true;
    }

    const auto get = [&args](const std::string &name) -> std::optional<std::int64_t> {
      const auto it = args.find(name);
      return it == args.end() ? std::nullopt : number(it->second);
    };

    // How many streams the client runs (it may have dropped some after a failed SETUP)
    const auto confirmed = std::clamp<std::int64_t>(get(TESSERA_SDP_STREAMS).value_or(1), 1, static_cast<std::int64_t>(plan->streams.size()));

    for (int i = 1; i < confirmed; ++i) {
      const auto video = std::format("x-nv-video[{}].", i);
      const auto vqos = std::format("x-nv-vqos[{}].", i);
      const auto width = get(video + "clientViewportWd");
      const auto height = get(video + "clientViewportHt");
      const auto fps = get(video + "maxFPS");
      const auto max_bitrate = get(vqos + "bw.maximumBitrateKbps");
      if (!width || !height || !fps || !max_bitrate || *width < 1 || *width > 8192 || *height < 1 || *height > 8192 ||
          *fps < 1 || *fps > 1000 || *max_bitrate < 1) {
        BOOST_LOG(error) << "Multistream: stream "sv << i << " has missing or invalid attributes"sv;
        return false;
      }

      // Codec, colour space, chroma and intra refresh as stream 0; the rest per stream
      video::config_t monitor = config.monitor;
      monitor.width = static_cast<int>(*width);
      monitor.height = static_cast<int>(*height);
      monitor.framerate = static_cast<int>(*fps);
      monitor.framerateX100 = static_cast<int>(get(video + "clientRefreshRateX100").value_or(*fps * 100));
      monitor.slicesPerFrame = static_cast<int>(std::clamp<std::int64_t>(get(video + "videoEncoderSlicesPerFrame").value_or(1), 1, 64));
      monitor.numRefFrames = static_cast<int>(std::clamp<std::int64_t>(get(video + "maxNumReferenceFrames").value_or(1), 0, 16));
      monitor.dynamicRange = get(video + "dynamicRangeMode").value_or(0) != 0 ? 1 : 0;

      // As for stream 0: with a configured bitrate, leave room for FEC; otherwise use the maximum the client sent
      if (auto configured = get(std::format("x-ml-video[{}].configuredBitrateKbps", i)); configured && *configured > 0) {
        auto kbps = static_cast<double>(*configured);
        if (config::stream.fec_percentage <= 80) {
          kbps /= 100.0 / (100 - config::stream.fec_percentage);
        }
        monitor.bitrate = std::max(1, static_cast<int>(kbps));
      } else {
        monitor.bitrate = static_cast<int>(std::min<std::int64_t>(*max_bitrate, 1'000'000));
      }

      monitor.tessera_display = plan->streams[i].display;
      monitor.tessera_stream = i;
      config.tessera_monitors.push_back(std::move(monitor));
    }

    // The host's bitrate limit applies to all streams together
    if (config::video.max_bitrate > 0) {
      std::vector<std::uint32_t> kbps {static_cast<std::uint32_t>(config.monitor.bitrate)};
      for (const auto &m : config.tessera_monitors) {
        kbps.push_back(static_cast<std::uint32_t>(m.bitrate));
      }
      kbps = multistream::cap_bitrates(std::move(kbps), static_cast<std::uint32_t>(config::video.max_bitrate));
      config.monitor.bitrate = static_cast<int>(kbps[0]);
      for (std::size_t i = 0; i < config.tessera_monitors.size(); ++i) {
        config.tessera_monitors[i].bitrate = static_cast<int>(kbps[i + 1]);
      }
    }

    BOOST_LOG(info) << "Multistream: client runs "sv << confirmed << " streams"sv;
    return true;
  }

}  // namespace tessera::host
