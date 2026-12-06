/**
 * @file src/tessera/multistream_host.cpp
 * @brief [fork] Tessera: the host side of multistream (protocol/multistream.md).
 */
// standard includes
#include <algorithm>
#include <array>
#include <atomic>
#include <charconv>
#include <chrono>
#include <cstdint>
#include <format>
#include <mutex>
#include <tuple>
#include <variant>

// local includes
#include "client_permissions.h"
#include "display_session.h"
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

    /// Streams the host can run now, stream 0 included.
    std::uint32_t host_max_streams() {
      if (!video::tessera_supports_multistream()) {
        return 1;
      }
      return static_cast<std::uint32_t>(std::clamp(config::tessera.max_streams, 1, TESSERA_MAX_STREAMS));
    }

    /// How long the virtual displays stay after a lost connection, so the client can resume on them.
    constexpr auto lost_connection_grace = 60s;

    /**
     * The virtual displays of the running app (one set at a time until Phase 5).
     *
     * Lock order: the RTSP server's session list, then display_session_mutex. rtsp_stream::session_count() ends
     * stopped sessions, which release their displays, so it must not be called with display_session_mutex held.
     */
    std::mutex display_session_mutex;
    std::shared_ptr<display_session_t> active_display_session;  ///< Guarded by display_session_mutex.
    /// Bumped whenever the displays are reused, replaced or removed, so a scheduled removal knows it is stale.
    std::uint64_t display_generation = 0;  ///< Guarded by display_session_mutex.

    /// Phase 4: an ordinary session turned the host's other monitors off through Sunshine's display configuration.
    std::atomic_bool ordinary_blanking {false};
    /// Bumped whenever streaming starts, so a scheduled restore of the monitors knows it is stale.
    std::atomic<std::uint64_t> streaming_generation {0};

    /// The host setting for a Phase 4 feature ("off" if unreadable).
    blanking::setting_e host_setting(const std::string &value) {
      return blanking::parse_setting(value).value_or(blanking::setting_e::off);
    }

    /**
     * @brief Phase 4: the host's other monitors back after an ordinary session, if no session streams again.
     * @param generation streaming_generation when the restore was decided.
     * @param check_sessions Ask the RTSP server whether a session streams (not from the end of a stream, which may hold
     *        its session list).
     */
    void restore_ordinary_monitors(std::uint64_t generation, bool check_sessions) {
      if (generation != streaming_generation.load() || (check_sessions && rtsp_stream::session_count() > 0)) {
        return;
      }
      if (ordinary_blanking.exchange(false)) {
        BOOST_LOG(info) << "Tessera: turning the host's monitors back on"sv;
        display_device::revert_configuration();
      }
    }

    bool same_displays(const std::vector<multistream::client_display_t> &a, const std::vector<multistream::client_display_t> &b) {
      return std::ranges::equal(a, b, [](const multistream::client_display_t &x, const multistream::client_display_t &y) {
        return x.key == y.key && x.width == y.width && x.height == y.height && modes::same_refresh(x.refresh, y.refresh) &&
               x.hdr == y.hdr && x.dpi == y.dpi && x.x == y.x && x.y == y.y;
      });
    }

    /// Removes the virtual displays. Requires display_session_mutex.
    void revert_locked() {
      ++display_generation;
      if (active_display_session) {
        active_display_session->revert();
        active_display_session.reset();
      }
    }

    /**
     * @brief Removes the virtual displays a lost connection left, unless a client streams again or they changed since.
     * @param generation display_generation when the removal was scheduled.
     */
    void remove_unused_displays(std::uint64_t generation) {
      if (rtsp_stream::session_count() > 0) {
        return;  // The end of that session decides
      }
      std::lock_guard lock {display_session_mutex};
      if (generation == display_generation && active_display_session) {
        BOOST_LOG(info) << "Multistream: no client resumed; removing the virtual displays"sv;
        revert_locked();
      }
    }

    /**
     * @brief The host displays for a launch, in stream order.
     */
    struct host_displays_t {
      std::vector<std::string> names;  ///< \\.\DISPLAYn
      bool shared = false;  ///< Another client's displays (TESSERA_REASON_SHARED).
      bool blanked = false;  ///< Phase 4: the host's own monitors are off.
      blanking::refusal_e blank_refusal = blanking::refusal_e::none;  ///< Phase 4: why they stayed on.
    };

    /**
     * @brief One virtual display per client monitor: reused when the same client resumes with the same monitors,
     *        shared (unchanged) while another client streams them, otherwise created anew.
     * @param others_streaming A streaming session is running (rtsp_stream::session_count(), read before the lock).
     * @return The displays in stream order, or the reason there are none.
     */
    /// Phase 4: how often a session with the host's monitors off checks that they stay off.
    constexpr auto blank_watch_interval = 2s;

    /**
     * @brief Phase 4: checks every few seconds that the session's monitors stay off (display_session_t::keep_blanked),
     *        for as long as the session is the active one.
     */
    void watch_blanking(std::weak_ptr<display_session_t> watched) {
      task_pool.pushDelayed([watched]() {
        std::lock_guard lock {display_session_mutex};
        const auto session = watched.lock();
        if (!session || session != active_display_session) {
          return;
        }
        if (session->keep_blanked()) {
          watch_blanking(watched);
        }
      }, blank_watch_interval);
    }

    std::variant<host_displays_t, tessera_reason_e> virtual_displays(const rtsp_stream::launch_session_t &launch_session, const std::vector<multistream::client_display_t> &clients, bool others_streaming) {
      std::lock_guard lock {display_session_mutex};
      ++display_generation;  // A removal scheduled after a lost connection no longer applies
      const bool exist = active_display_session != nullptr;
      switch (multistream::choose_display_reuse(exist, exist && same_displays(active_display_session->clients(), clients), others_streaming)) {
        case multistream::display_reuse_e::reuse:
          BOOST_LOG(info) << "Multistream: reusing the virtual displays"sv;
          return host_displays_t {active_display_session->displays(), false, active_display_session->blanked(), active_display_session->blank_refusal()};
        case multistream::display_reuse_e::share:
          BOOST_LOG(info) << "Multistream: another client is streaming; sharing its "sv << active_display_session->displays().size() << " displays"sv;
          return host_displays_t {active_display_session->displays(), true, active_display_session->blanked(), active_display_session->blank_refusal()};
        case multistream::display_reuse_e::replace:
          revert_locked();
          break;
        case multistream::display_reuse_e::create:
          break;
      }

      if (auto probe = vdd::vdd_client_t::open(); !probe) {
        BOOST_LOG(warning) << "Multistream: no virtual display driver: "sv << probe.error().to_string();
        return TESSERA_REASON_NO_DISPLAY_DRIVER;
      }
      display_session_t::options_t options;
      options.client_name = launch_session.client_name;
      options.client_cert = launch_session.client_cert;
      options.make_primary = config::tessera.make_primary;
      options.adapter_name = config::video.adapter_name;
      options.blank = launch_session.tessera && launch_session.tessera->blank.active();
      auto session = display_session_t::create(clients, options);
      if (!session) {
        BOOST_LOG(error) << "Multistream: creating the virtual displays failed: "sv << session.error().to_string();
        return TESSERA_REASON_DISPLAY_FAILED;
      }
      active_display_session = std::move(session).value();
      if (active_display_session->blanked()) {
        watch_blanking(active_display_session);
      }
      return host_displays_t {active_display_session->displays(), false, active_display_session->blanked(), active_display_session->blank_refusal()};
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
  }  // namespace

  void add_serverinfo(boost::property_tree::ptree &tree) {
    tree.put("root."s + TESSERA_SERVERINFO_MULTISTREAM, TESSERA_MULTISTREAM_VERSION);
    tree.put("root."s + TESSERA_SERVERINFO_MAX_STREAMS, std::min<std::uint32_t>(host_max_streams(), static_cast<std::uint32_t>(video::tessera_encoder_sessions())));
  }

  void plan_launch(rtsp_stream::launch_session_t &launch_session, std::string_view version, std::string_view displays, std::string_view blank, std::string_view lock) {
    launch_session.tessera.reset();

    // Phase 4: the client's choices, else the host's settings
    const auto blank_choice = blanking::parse_flag(blank);
    const auto lock_choice = blanking::parse_flag(lock);
    const auto blank_setting = host_setting(config::tessera.blank_monitors);
    const auto lock_setting = host_setting(config::tessera.lock_input);
    const bool may_blank = blank_choice.value_or(blank_setting == blanking::setting_e::on);
    const bool may_lock = lock_choice.value_or(lock_setting == blanking::setting_e::on);
    if (displays.empty() && !may_blank && !may_lock && !blank_choice && !lock_choice) {
      return;
    }

    auto plan = std::make_shared<launch_plan_t>();
    launch_session.tessera = plan;
    plan->display_list = !displays.empty();
    plan->host_control = blank_choice.has_value() || lock_choice.has_value();
    const bool local_user = (may_blank || may_lock) && local_input::local_user_active();
    plan->blank = blanking::decide(blank_choice, blank_setting, local_user);
    plan->lock = blanking::decide(lock_choice, lock_setting, local_user);
    if (plan->lock.active() && local_input::virtual_hid_present()) {
      plan->lock.refusal = blanking::refusal_e::virtual_hid;
    }
    if (plan->blank.wanted || plan->lock.wanted) {
      BOOST_LOG(info) << "Tessera: host monitors off: "sv << plan->blank.reply() << ", host input locked: "sv << plan->lock.reply();
    }
    if (displays.empty()) {
      return;
    }
    const auto single = [&plan](tessera_reason_e reason) {
      plan->streams.clear();
      plan->reason = reason;
      BOOST_LOG(info) << "Multistream: one stream ("sv << multistream::reason_token(reason) << ')';
    };

    if (number(version).value_or(0) < 1) {
      single(TESSERA_REASON_INVALID_REQUEST);
      return;
    }
    auto requested = multistream::parse_display_list(displays);
    if (!requested) {
      BOOST_LOG(warning) << "Multistream: invalid display list: "sv << requested.error().to_string();
      single(TESSERA_REASON_INVALID_REQUEST);
      return;
    }
    plan->requested = requested->size();
    if (!multistream::matches_mode(requested->front(), launch_session.width, launch_session.height, launch_session.fps)) {
      BOOST_LOG(warning) << "Multistream: display 0 doesn't match the launch mode"sv;
      single(TESSERA_REASON_INVALID_REQUEST);
      return;
    }
    if (!video::tessera_supports_multistream()) {
      single(TESSERA_REASON_UNSUPPORTED);
      return;
    }

    multistream::limits_t limits;
    limits.host_max = host_max_streams();
    limits.encoder_max = static_cast<std::uint32_t>(video::tessera_encoder_sessions());
    limits.permitted = permissions::multistream_allowed(launch_session.client_cert);
    auto decision = multistream::plan_streams(requested->size(), limits);

    if (decision.streams < 2) {
      single(decision.reason);
      return;
    }

    std::vector<std::string> host_displays;
    if (config::tessera.display_source == "physical") {
      host_displays = active_displays();
      if (host_displays.size() < decision.streams) {
        decision.streams = static_cast<std::uint32_t>(std::max<std::size_t>(host_displays.size(), 1));
        decision.reason = TESSERA_REASON_HOST_LIMIT;
      }
      if (decision.streams < 2) {
        single(decision.reason);
        return;
      }
    } else {
      const std::vector<multistream::client_display_t> clients(requested->begin(), requested->begin() + decision.streams);
      const bool others_streaming = rtsp_stream::session_count() > 0;  // Before the display lock (see its comment)
      auto displays_or_reason = virtual_displays(launch_session, clients, others_streaming);
      if (const auto *reason = std::get_if<tessera_reason_e>(&displays_or_reason)) {
        single(*reason);
        return;
      }
      auto displays = std::get<host_displays_t>(std::move(displays_or_reason));
      // Phase 4: the reply says how the displays are (a reused or shared set keeps its state)
      if (plan->blank.active() || displays.blanked) {
        plan->blank.wanted = true;
        plan->blank.refusal = displays.blanked ? blanking::refusal_e::none : displays.blank_refusal;
        if (!displays.blanked && plan->blank.refusal == blanking::refusal_e::none) {
          plan->blank.wanted = false;  // reused displays made without it
        }
      }
      if (displays.shared) {
        decision = multistream::share_displays(decision, displays.names.size());
        if (decision.streams < 2) {
          single(decision.reason);
          return;
        }
      }
      host_displays = std::move(displays.names);
    }

    for (std::uint32_t i = 0; i < decision.streams; ++i) {
      stream_plan_t stream;
      stream.client = (*requested)[i];
      stream.display = host_displays[i];
      if (i > 0) {
        stream.ping_payload = random_ping_payload();
        if (stream.ping_payload.empty()) {
          single(TESSERA_REASON_HOST_LIMIT);
          return;
        }
      }
      plan->streams.push_back(std::move(stream));
    }
    plan->reason = decision.reason;
    BOOST_LOG(info) << "Multistream: "sv << plan->streams.size() << " of "sv << plan->requested << " displays"sv
                    << (decision.reason == TESSERA_REASON_NONE ? ""s : " ("s + std::string(multistream::reason_token(decision.reason)) + ')');
    for (std::size_t i = 0; i < plan->streams.size(); ++i) {
      const auto &s = plan->streams[i];
      BOOST_LOG(info) << "Multistream: stream "sv << i << ": "sv << s.client.width << 'x' << s.client.height << " on "sv << s.display;
    }
  }

  void revert_displays() {
    ordinary_blanking.store(false);  // Sunshine reverts its own display configuration alongside
    std::lock_guard lock {display_session_mutex};
    revert_locked();
  }

  void release_displays(bool client_quit) {
    // Phase 4: an ordinary session's blanking ends like virtual displays do: at once, or after the grace period
    if (ordinary_blanking.load()) {
      const auto generation = streaming_generation.load();
      if (client_quit) {
        restore_ordinary_monitors(generation, false);
      } else {
        task_pool.pushDelayed([generation]() {
          restore_ordinary_monitors(generation, true);
        }, lost_connection_grace);
      }
    }

    std::lock_guard lock {display_session_mutex};
    switch (multistream::choose_display_release(active_display_session != nullptr, client_quit)) {
      case multistream::display_release_e::keep:
        return;
      case multistream::display_release_e::remove_now:
        BOOST_LOG(info) << "Multistream: the client ended the stream; removing the virtual displays"sv;
        revert_locked();
        return;
      case multistream::display_release_e::remove_later:
        {
          const auto generation = ++display_generation;
          BOOST_LOG(info) << "Multistream: the client's connection was lost; keeping the virtual displays for "sv
                          << std::chrono::duration_cast<std::chrono::seconds>(lost_connection_grace).count() << " s"sv;
          auto task = [generation]() {
            remove_unused_displays(generation);
          };
          task_pool.pushDelayed(task, lost_connection_grace);
          return;
        }
    }
  }

  void add_launch_reply(const rtsp_stream::launch_session_t &launch_session, boost::property_tree::ptree &tree) {
    const auto *plan = plan_of(launch_session);
    if (!plan) {
      return;
    }
    if (plan->host_control) {
      tree.put("root."s + TESSERA_LAUNCH_BLANK, std::string(plan->blank.reply()));
      tree.put("root."s + TESSERA_LAUNCH_LOCK, std::string(plan->lock.reply()));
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
    if (!plan || !plan->blank.active() || is_multistream(launch_session)) {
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

  bool locks_input(const rtsp_stream::launch_session_t &launch_session) {
    const auto *plan = plan_of(launch_session);
    return plan && plan->lock.active();
  }

  void streaming_started(bool lock_input) {
    ++streaming_generation;
    if (lock_input) {
      local_input::set_locked(true);
    }
  }

  void streaming_stopped() {
    local_input::set_locked(false);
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
    if (!plan || plan->streams.size() < 2) {
      return true;
    }

    // Stream 0 shows the client's primary monitor on the planned display, whatever the client does next
    config.monitor.tessera_display = plan->streams[0].display;
    config.monitor.tessera_stream = 0;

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
