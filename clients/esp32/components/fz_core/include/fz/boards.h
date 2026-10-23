// Per-widget state for scenes, covers and the heating line. Ported from SceneBoard.kt,
// CoverBoard.kt and ClimateBoard.kt.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

#include "fz/proto.h"

namespace fz::client {

// ---- scenes ----

// Scene names from the hub, and the short highlight a tap leaves behind. A scene has no steady
// on/off state, so the tile cannot show that it ran: it lights up for kFlashMs after a tap. An
// error `ack` cancels that.
class SceneBoard {
 public:
  static constexpr std::int64_t kFlashMs = 1200;

  void apply_snapshot(const std::vector<proto::EntityState>& entities);
  void apply_delta(const std::vector<proto::EntityState>& entities);
  const std::map<std::string, std::string>& names() const { return names_; }

  proto::Command activate(const std::string& entity_id, std::int64_t now_ms);
  void on_ack(const std::string& request_id, bool ok);
  void drop_pending();
  // The scenes that are lit now. Drops the ones that have run out.
  std::set<std::string> flashing(std::int64_t now_ms);

  // A readable name for a scene the hub has not reported: scene.movie_night is "Movie night".
  static std::string fallback_name(const std::string& entity_id);

 private:
  std::map<std::string, std::string> names_;
  std::map<std::string, std::int64_t> flash_until_;
  std::map<std::string, std::string> pending_;
  int next_id_ = 0;
};

// ---- covers ----

// A Home Assistant cover service the panel can call.
enum class CoverOp { Open, Stop, Close };
const char* cover_service(CoverOp op);  // "cover.open_cover"
const char* cover_wire(CoverOp op);     // "open"
std::optional<CoverOp> cover_op_from_name(const std::string& name);

enum class CoverMotion { Open, Closed, Opening, Closing, Unavailable };

// What one cover (or a group of them) shows. position is 0 closed to 100 open.
struct CoverFace {
  std::string entity_id;
  CoverMotion motion = CoverMotion::Unavailable;
  std::optional<int> position;
};

// Cover state from the hub, and the commands a tap sends. There is no optimistic state: Home
// Assistant moves a cover to `opening` or `closing` right after the call, and that `entity_delta`
// is what the panel shows. A failed call changes nothing on screen.
class CoverBoard {
 public:
  void apply_snapshot(const std::vector<proto::EntityState>& entities);
  void apply_delta(const std::vector<proto::EntityState>& entities);
  const std::map<std::string, CoverFace>& faces() const { return covers_; }
  const CoverFace* face(const std::string& entity_id) const;

  proto::Command command(CoverOp op, const std::string& entity_id);

  static CoverMotion motion_of(const std::string& state);
  // One face for a tile that names several covers. A moving cover wins, then any open one; closed
  // only when every known cover is closed. Covers that are missing or unavailable are ignored;
  // nullopt means none is usable.
  static std::optional<CoverFace> aggregate(const std::vector<const CoverFace*>& faces);
  // What a tap on a tile without buttons does: stop a moving cover, else flip it.
  static std::optional<CoverOp> tap_op(const CoverFace* face);

 private:
  std::map<std::string, CoverFace> covers_;
  int next_id_ = 0;
};

// ---- climate ----

struct ClimateFace {
  std::string entity_id;
  std::string name;
  std::string mode;
  std::optional<std::string> action;
  std::optional<int> current;  // tenths
  std::optional<int> target;
  bool unavailable = false;
};

// Optimistic setpoint and mode for the heating line. A drag holds the finger the same way a
// dimmer does.
class ClimateBoard {
 public:
  void apply_snapshot(const std::vector<proto::EntityState>& entities);
  void apply_delta(const std::vector<proto::EntityState>& entities);
  void on_ack(const std::string& request_id, bool ok);
  void drop_pending();

  std::optional<ClimateFace> face(const std::string& entity_id) const;
  std::map<std::string, ClimateFace> faces() const;

  void begin_drag(const std::string& entity_id);
  void preview(const std::string& entity_id, int tenths);
  void end_drag(const std::string& entity_id);
  std::optional<proto::Command> set_target(const std::string& entity_id, int tenths);
  std::optional<proto::Command> set_mode(const std::string& entity_id, const std::string& mode);

 private:
  struct Slot {
    std::string id;
    std::string name;
    std::string mode = "auto";
    std::optional<std::string> action;
    std::optional<int> current, target;
    bool unavailable = false;
    std::optional<std::pair<std::string, int>> pending_target;
    std::optional<std::pair<std::string, std::string>> pending_mode;
    std::optional<int> drag;

    explicit Slot(std::string slot_id = {}) : id(slot_id), name(std::move(slot_id)) {}
    int shown_target() const;
  };

  static Slot slot_from(const proto::EntityState& entity);
  proto::Command command(const std::string& request_id, const std::string& entity_id, const std::string& service,
                         json::Value data);

  std::map<std::string, Slot> slots_;
  std::set<std::string> dragging_;
  int next_id_ = 0;
};

}  // namespace fz::client
