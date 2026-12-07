/**
 * @file src/tessera/display_group.h
 * @brief [fork] Tessera: one client's virtual displays (docs/phase-5-design.md, ADR 0011).
 */
#pragma once

// standard includes
#include <memory>
#include <string>
#include <vector>

// local includes
#include "tessera/display_topology.h"
#include "tessera/multistream.h"
#include "tessera/result.h"

namespace tessera::host {

  /**
   * @brief One virtual display per client monitor, on the group's own driver handle.
   * @details Creating it adds every display in one request (ADR 0006) and waits until Windows has activated them.
   *          Where they go is the display arbiter's business (display_arbiter_t); so are the journal and restoring the
   *          host's layout. If the host dies, the driver drops the displays with the handle.
   */
  class display_group_t {
  public:
    struct options_t {
      std::string label;  ///< groups::client_label(): the displays are `<label>-<n>`, n left to right.
      std::string client_cert;  ///< PEM; with each monitor key it makes the monitor's stable ID.
      std::string adapter_name;  ///< GPU to render on (Sunshine's adapter_name); empty = the high-performance GPU.
    };

    /**
     * @brief Adds the displays.
     * @param clients The client's monitors in stream order.
     */
    static result_t<std::unique_ptr<display_group_t>> create(const std::vector<multistream::client_display_t> &clients, const options_t &options);

    ~display_group_t();

    display_group_t(const display_group_t &) = delete;
    display_group_t &operator=(const display_group_t &) = delete;

    /// \\.\DISPLAYn of each display, in stream order.
    const std::vector<std::string> &displays() const {
      return displays_;
    }

    /// Each display's name in Windows (`<label>-<n>`), in stream order.
    const std::vector<std::string> &names() const {
      return names_;
    }

    /// What the displays were made for (to reuse them when the client returns).
    const std::vector<multistream::client_display_t> &clients() const {
      return clients_;
    }

    /// The displays' paths as Windows activated them (their positions are the arbiter's to set).
    const std::vector<display::path_t> &paths() const {
      return paths_;
    }

    /// Removes the displays and waits until Windows has let them go (also done by the destructor).
    void remove();

  private:
    struct impl_t;

    display_group_t();

    std::unique_ptr<impl_t> impl_;
    std::vector<std::string> displays_;
    std::vector<std::string> names_;
    std::vector<multistream::client_display_t> clients_;
    std::vector<display::path_t> paths_;
  };

}  // namespace tessera::host
