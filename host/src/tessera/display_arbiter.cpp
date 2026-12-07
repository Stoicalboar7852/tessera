/**
 * @file src/tessera/display_arbiter.cpp
 * @brief [fork] Tessera: Phase 5, the display layout of several clients (ADR 0011).
 */
// standard includes
#include <algorithm>
#include <chrono>
#include <thread>

// local includes
#include "desktop.h"
#include "display_arbiter.h"
#include "src/logging.h"

using namespace std::literals;

namespace tessera::host {

  namespace {
    constexpr auto settle_time = 1s;  ///< ADR 0006: let Windows finish before anything else changes the displays

    bool same_target(const display::path_t &a, const display::path_t &b) {
      return a.adapter_path == b.adapter_path && a.target_id == b.target_id;
    }

    bool same_displays(const std::vector<multistream::client_display_t> &a, const std::vector<multistream::client_display_t> &b) {
      return std::ranges::equal(a, b, [](const multistream::client_display_t &x, const multistream::client_display_t &y) {
        return x.key == y.key && x.width == y.width && x.height == y.height && modes::same_refresh(x.refresh, y.refresh) &&
               x.hdr == y.hdr && x.dpi == y.dpi && x.x == y.x && x.y == y.y;
      });
    }

    groups::rect_t rect_of(const display::path_t &path) {
      return {path.position_x, path.position_y, path.width, path.height};
    }

    std::string joined(const std::vector<std::string> &items) {
      std::string out;
      for (const auto &item : items) {
        out += (out.empty() ? "" : ", ") + item;
      }
      return out;
    }
  }  // namespace

  display_arbiter_t::~display_arbiter_t() {
    release_all();
  }

  display::topology_t display_arbiter_t::layout(const std::vector<const group_t *> &groups, bool blank, const settings_t &settings) const {
    display::topology_t wanted;
    std::vector<groups::rect_t> host_rects;
    if (!blank) {
      for (const auto &path : host_.paths) {
        wanted.paths.push_back(path);
        host_rects.push_back(rect_of(path));
      }
    }

    std::vector<groups::group_t> placing;
    for (const auto *group : groups) {
      placing.push_back({multistream::layout(group->displays->clients()), group->primary ? groups::placement_e::right : settings.placement});
    }
    const auto placed = groups::arrange(host_rects, placing);

    std::optional<std::size_t> main;
    for (std::size_t i = 0; i < groups.size(); ++i) {
      const auto &paths = groups[i]->displays->paths();
      for (std::size_t j = 0; j < paths.size() && j < placed[i].size(); ++j) {
        auto path = paths[j];
        path.position_x = placed[i][j].x;
        path.position_y = placed[i][j].y;
        if (groups[i]->primary && j == 0) {
          main = wanted.paths.size();
        }
        wanted.paths.push_back(std::move(path));
      }
    }

    // Windows' main display is the one at (0, 0): the primary client's first display if configured (or if the
    // host's monitors are off), otherwise the host's as it was
    std::optional<std::size_t> origin = main && (settings.make_primary || blank) ? main : std::nullopt;
    if (!origin && !wanted.paths.empty() && std::ranges::none_of(wanted.paths, &display::path_t::is_primary)) {
      origin = 0;
    }
    if (origin) {
      const auto dx = wanted.paths[*origin].position_x;
      const auto dy = wanted.paths[*origin].position_y;
      for (auto &path : wanted.paths) {
        path.position_x -= dx;
        path.position_y -= dy;
      }
    }
    return wanted;
  }

  status_t display_arbiter_t::apply(const settings_t &settings) {
    std::vector<const group_t *> all;
    for (const auto &group : groups_) {
      all.push_back(&group);
    }
    const bool has_primary = std::ranges::any_of(groups_, &group_t::primary);
    const bool blank = blank_wanted_ && has_primary;

    auto wanted = layout(all, blank, settings);
    display::restore_options_t options;
    options.save_to_database = !blank;  // Phase 4: Windows mustn't remember the monitors off for this set of monitors
    auto status = display::apply(wanted, options);
    if (!status && blank) {
      BOOST_LOG(warning) << "Multistream: turning the host's monitors off failed, so they stay on: "sv << status.error().to_string();
      blank_wanted_ = false;
      blank_refusal_ = blanking::refusal_e::failed;
      wanted = layout(all, false, settings);
      options = {};
      status = display::apply(wanted, options);
    }
    if (!status) {
      return status;
    }
    blanked_ = blank && blank_wanted_;
    applied_ = std::move(wanted);
    if (journal_ && !journal_id_.empty()) {
      if (auto st = journal_->mark_applied(journal_id_, display::to_json(applied_)); !st) {
        BOOST_LOG(warning) << "Multistream: journal: "sv << st.error().to_string();
      }
    }
    BOOST_LOG(info) << "Multistream: display layout for "sv << groups_.size() << " client(s)"sv << (blanked_ ? ", the host's monitors off"sv : ""sv) << ":\n"sv
                    << display::describe(applied_);
    std::this_thread::sleep_for(settle_time);
    return {};
  }

  result_t<display_arbiter_t::acquired_t> display_arbiter_t::acquire(const request_t &request, const settings_t &settings) {
    const auto existing = std::ranges::find(groups_, request.client_id, &group_t::client_id);
    const auto describe = [this, &request](const group_t &group, bool reused) {
      acquired_t acquired;
      acquired.displays = group.displays->displays();
      acquired.names = group.displays->names();
      acquired.reused = reused;
      acquired.blanked = group.primary && blanked_;
      if (group.primary && request.blank && !blanked_) {
        acquired.blank_refusal = blank_refusal_ == blanking::refusal_e::none ? blanking::refusal_e::failed : blank_refusal_;
      }
      return acquired;
    };
    if (existing != groups_.end() && same_displays(existing->displays->clients(), request.clients)) {
      BOOST_LOG(info) << "Multistream: "sv << existing->label << " returned; reusing its displays ("sv << joined(existing->displays->names()) << ')';
      return describe(*existing, true);
    }

    // The host's own layout, before the first virtual display: what a crash restore and the last departure bring back
    if (groups_.empty()) {
      auto host = display::capture();
      if (!host) {
        return host.error();
      }
      host_ = std::move(host).value();
      auto journal_path = state::state_journal_t::default_path();
      if (!journal_path) {
        return journal_path.error();
      }
      journal_.emplace(state::state_journal_t::options_t {journal_path.value()});
      auto id = journal_->begin("display_topology", "tessera-host multistream", display::to_json(host_));
      if (!id) {
        journal_.reset();
        return id.error();
      }
      journal_id_ = id.value();
      blank_wanted_ = false;
      blanked_ = false;
      blank_refusal_ = blanking::refusal_e::none;
      reblanks_ = 0;
    }

    std::vector<std::string> used;
    for (const auto &group : groups_) {
      if (group.client_id != request.client_id) {
        used.push_back(group.label);
      }
    }
    const auto label = groups::client_label(request.client_name, used);

    // A client that returns with other monitors: only its own displays are replaced
    std::optional<std::size_t> index;
    if (existing != groups_.end()) {
      index = static_cast<std::size_t>(existing - groups_.begin());
      BOOST_LOG(info) << "Multistream: "sv << existing->label << " returned with other monitors; replacing its displays"sv;
      existing->displays->remove();
    }

    display_group_t::options_t options;
    options.label = label;
    options.client_cert = request.client_cert;
    options.adapter_name = settings.adapter_name;
    auto created = display_group_t::create(request.clients, options);
    const auto undo = [this, &index, &settings]() {
      if (index) {
        groups_.erase(groups_.begin() + static_cast<std::ptrdiff_t>(*index));
      }
      if (groups_.empty()) {
        restore_host_layout();
      } else if (auto st = apply(settings); !st) {
        BOOST_LOG(error) << "Multistream: arranging the other clients' displays failed: "sv << st.error().to_string();
      }
    };
    if (!created) {
      undo();
      return created.error();
    }

    group_t group {request.client_id, label, request.primary, std::move(created).value()};
    if (index) {
      groups_[*index] = std::move(group);
    } else {
      index = groups_.size();
      groups_.push_back(std::move(group));
    }
    if (request.primary) {
      blank_wanted_ = request.blank;
      blank_refusal_ = blanking::refusal_e::none;
      reblanks_ = 0;
    }
    if (auto st = apply(settings); !st) {
      groups_[*index].displays->remove();
      undo();
      return st.error();
    }
    const auto &placed = groups_[*index];
    BOOST_LOG(info) << "Multistream: "sv << (placed.primary ? "primary"sv : "joined"sv) << " client "sv << placed.label << " has "sv
                    << joined(placed.displays->names()) << " ("sv << joined(placed.displays->displays()) << ')';
    return describe(placed, false);
  }

  void display_arbiter_t::release(std::string_view client_id, const settings_t &settings) {
    const auto it = std::ranges::find(groups_, client_id, &group_t::client_id);
    if (it == groups_.end()) {
      return;
    }

    // Windows on its displays go to the main display of what remains, while that display is still where it is now
    std::vector<const group_t *> remaining;
    for (const auto &group : groups_) {
      if (&group != &*it) {
        remaining.push_back(&group);
      }
    }
    const bool blank_stays = blank_wanted_ && !it->primary && std::ranges::any_of(remaining, &group_t::primary);
    const auto next = layout(remaining, blank_stays, settings);
    if (const auto main = std::ranges::find_if(next.paths, &display::path_t::is_primary); main != next.paths.end()) {
      if (auto now = display::capture()) {
        const auto active = std::ranges::find_if(now->paths, [&main](const display::path_t &p) {
          return same_target(p, *main);
        });
        if (active != now->paths.end()) {
          const auto moved = desktop::move_windows(it->displays->displays(), active->gdi_name);
          BOOST_LOG(info) << "Multistream: moved "sv << moved << " window(s) from "sv << it->label << "'s displays to "sv << active->gdi_name;
        }
      }
    }

    BOOST_LOG(info) << "Multistream: removing "sv << it->label << "'s displays ("sv << joined(it->displays->names()) << ')';
    it->displays->remove();
    if (it->primary) {
      // Phase 4: the monitors come back with the primary's departure
      blank_wanted_ = false;
      blank_refusal_ = blanking::refusal_e::none;
    }
    groups_.erase(it);

    if (groups_.empty()) {
      restore_host_layout();
    } else if (auto st = apply(settings); !st) {
      BOOST_LOG(error) << "Multistream: arranging the remaining displays failed: "sv << st.error().to_string();
    }
  }

  void display_arbiter_t::release_all() {
    for (auto it = groups_.rbegin(); it != groups_.rend(); ++it) {
      it->displays->remove();
    }
    groups_.clear();
    if (journal_ || !host_.paths.empty()) {
      restore_host_layout();
    }
  }

  void display_arbiter_t::restore_host_layout() {
    blank_wanted_ = false;
    blanked_ = false;
    // Windows usually brings back the saved layout for the remaining monitors by itself; only change it if not
    if (!host_.paths.empty()) {
      auto current = display::capture();
      if (current && !display::compare(host_, current.value()).empty()) {
        std::this_thread::sleep_for(settle_time);
        if (auto st = display::apply(host_); !st) {
          BOOST_LOG(error) << "Multistream: restoring the display layout failed: "sv << st.error().to_string();
          if (auto fallback = display::apply_database_current(); !fallback) {
            BOOST_LOG(error) << "Multistream: fallback failed: "sv << fallback.error().to_string();
          }
        }
      }
    }
    if (journal_ && !journal_id_.empty()) {
      if (auto st = journal_->remove(journal_id_); !st) {
        BOOST_LOG(warning) << "Multistream: journal entry kept: "sv << st.error().to_string();
      }
    }
    journal_.reset();
    journal_id_.clear();
    host_ = {};
    applied_ = {};
    BOOST_LOG(info) << "Multistream: virtual displays removed; the host's layout is back"sv;
  }

  bool display_arbiter_t::keep_blanked() {
    // More than this, and the monitor is waking up over and over: leave it on rather than flicker
    constexpr int max_reblanks = 5;

    if (!blanked_) {
      return false;
    }
    auto now = display::capture();
    if (!now) {
      BOOST_LOG(warning) << "Multistream: can't read the display topology: "sv << now.error().to_string();
      return true;
    }
    switch (blanking::check_blanked(applied_, *now)) {
      case blanking::watch_e::held:
        return true;
      case blanking::watch_e::released:
        BOOST_LOG(info) << "Multistream: the display layout was changed outside the host; the host's monitors stay as they are"sv;
        blanked_ = false;
        blank_wanted_ = false;
        return false;
      case blanking::watch_e::reblank:
        break;
    }
    if (++reblanks_ > max_reblanks) {
      BOOST_LOG(warning) << "Multistream: Windows keeps turning the host's monitors on; leaving them on"sv;
      blanked_ = false;
      blank_wanted_ = false;
      return false;
    }
    BOOST_LOG(info) << "Multistream: Windows turned a monitor on by itself; turning it off again ("sv << reblanks_ << " of "sv << max_reblanks << ')';
    display::restore_options_t options;
    options.save_to_database = false;
    if (auto st = display::apply(applied_, options); !st) {
      BOOST_LOG(warning) << "Multistream: turning the monitor off again failed: "sv << st.error().to_string();
    }
    return true;
  }

  void display_arbiter_t::host_layout_changed(const settings_t &settings) {
    if (groups_.empty()) {
      return;
    }
    auto now = display::capture();
    if (!now) {
      BOOST_LOG(warning) << "Multistream: can't read the display topology: "sv << now.error().to_string();
      return;
    }
    display::topology_t host;
    for (const auto &path : now->paths) {
      const bool ours = std::ranges::any_of(groups_, [&path](const group_t &group) {
        return std::ranges::any_of(group.displays->paths(), [&path](const display::path_t &p) {
          return same_target(p, path);
        });
      });
      if (!ours) {
        host.paths.push_back(path);
      }
    }
    if (host.paths.empty()) {
      return;  // Nothing of the host's is on: keep what was journaled
    }
    BOOST_LOG(info) << "Multistream: the host's own layout changed; placing the clients' displays beside it again"sv;
    host_ = std::move(host);
    if (journal_ && !journal_id_.empty()) {
      static_cast<void>(journal_->remove(journal_id_));
      journal_id_.clear();
      if (auto id = journal_->begin("display_topology", "tessera-host multistream", display::to_json(host_))) {
        journal_id_ = id.value();
      } else {
        BOOST_LOG(warning) << "Multistream: journal: "sv << id.error().to_string();
      }
    }
    if (auto st = apply(settings); !st) {
      BOOST_LOG(error) << "Multistream: arranging the clients' displays failed: "sv << st.error().to_string();
    }
  }

  bool display_arbiter_t::has(std::string_view client_id) const {
    return std::ranges::find(groups_, client_id, &group_t::client_id) != groups_.end();
  }

  std::vector<std::string> display_arbiter_t::displays_of(std::string_view client_id) const {
    const auto it = std::ranges::find(groups_, client_id, &group_t::client_id);
    return it == groups_.end() ? std::vector<std::string> {} : it->displays->displays();
  }

  std::vector<display_arbiter_t::group_info_t> display_arbiter_t::groups() const {
    std::vector<group_info_t> result;
    for (const auto &group : groups_) {
      result.push_back({group.client_id, group.label, group.primary, group.displays->names(), group.displays->displays()});
    }
    return result;
  }

}  // namespace tessera::host
