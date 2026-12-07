#include "fz/boards.h"

#include "fz/psram_alloc.h"

#include <algorithm>

#include "fz/text.h"

namespace fz::client {

namespace {

proto::Command make_command(const std::string& request_id, const std::string& entity_id, const std::string& service,
                            json::Value data = json::Value::object()) {
  proto::Command c;
  c.request_id = request_id;
  c.name = proto::kCallService;
  c.entity_id = entity_id;
  c.service = service;
  c.data = std::move(data);
  return c;
}

bool unavailable_state(const std::string& state) { return state == "unavailable" || state == "unknown"; }

}  // namespace

// ---- scenes ----

void SceneBoard::apply_snapshot(const std::vector<proto::EntityState>& entities) {
  names_.clear();
  apply_delta(entities);
}

void SceneBoard::apply_delta(const std::vector<proto::EntityState>& entities) {
  for (const proto::EntityState& e : entities) {
    if (e.kind == proto::EntityKind::Scene) names_[to_std(e.id)] = to_std(e.name);
  }
}

proto::Command SceneBoard::activate(const std::string& entity_id, std::int64_t now_ms) {
  std::string request_id = "scene-" + std::to_string(++next_id_);
  pending_[request_id] = entity_id;
  flash_until_[entity_id] = now_ms + kFlashMs;
  return make_command(request_id, entity_id, "scene.turn_on");
}

void SceneBoard::on_ack(const std::string& request_id, bool ok) {
  auto it = pending_.find(request_id);
  if (it == pending_.end()) return;
  std::string entity_id = it->second;
  pending_.erase(it);
  if (!ok) flash_until_.erase(entity_id);
}

void SceneBoard::drop_pending() {
  pending_.clear();
  flash_until_.clear();
}

std::set<std::string> SceneBoard::flashing(std::int64_t now_ms) {
  std::set<std::string> out;
  for (auto it = flash_until_.begin(); it != flash_until_.end();) {
    if (it->second <= now_ms) {
      it = flash_until_.erase(it);
    } else {
      out.insert(it->first);
      ++it;
    }
  }
  return out;
}

std::string SceneBoard::fallback_name(const std::string& entity_id) {
  auto dot = entity_id.find('.');
  std::string tail = dot == std::string::npos ? entity_id : entity_id.substr(dot + 1);
  std::replace(tail.begin(), tail.end(), '_', ' ');
  auto first = tail.find_first_not_of(" \t\r\n");
  auto last = tail.find_last_not_of(" \t\r\n");
  tail = first == std::string::npos ? std::string() : tail.substr(first, last - first + 1);
  return text::capitalize_first(tail);
}

// ---- covers ----

const char* cover_service(CoverOp op) {
  switch (op) {
    case CoverOp::Open: return "cover.open_cover";
    case CoverOp::Stop: return "cover.stop_cover";
    case CoverOp::Close: return "cover.close_cover";
  }
  return "";
}

const char* cover_wire(CoverOp op) {
  switch (op) {
    case CoverOp::Open: return "open";
    case CoverOp::Stop: return "stop";
    case CoverOp::Close: return "close";
  }
  return "";
}

std::optional<CoverOp> cover_op_from_name(const std::string& name) {
  for (CoverOp op : {CoverOp::Open, CoverOp::Stop, CoverOp::Close}) {
    if (name == cover_wire(op)) return op;
  }
  return std::nullopt;
}

CoverMotion CoverBoard::motion_of(const std::string& state) {
  if (state == "open") return CoverMotion::Open;
  if (state == "closed") return CoverMotion::Closed;
  if (state == "opening") return CoverMotion::Opening;
  if (state == "closing") return CoverMotion::Closing;
  return CoverMotion::Unavailable;
}

void CoverBoard::apply_snapshot(const std::vector<proto::EntityState>& entities) {
  covers_.clear();
  apply_delta(entities);
}

void CoverBoard::apply_delta(const std::vector<proto::EntityState>& entities) {
  for (const proto::EntityState& e : entities) {
    if (e.kind == proto::EntityKind::Cover) covers_[to_std(e.id)] = CoverFace{to_std(e.id), motion_of(to_std(e.state)), e.position};
  }
}

const CoverFace* CoverBoard::face(const std::string& entity_id) const {
  auto it = covers_.find(entity_id);
  return it == covers_.end() ? nullptr : &it->second;
}

proto::Command CoverBoard::command(CoverOp op, const std::string& entity_id) {
  return make_command("cover-" + std::to_string(++next_id_), entity_id, cover_service(op));
}

std::optional<CoverFace> CoverBoard::aggregate(const std::vector<const CoverFace*>& faces) {
  std::vector<const CoverFace*> known;
  for (const CoverFace* f : faces) {
    if (f != nullptr && f->motion != CoverMotion::Unavailable) known.push_back(f);
  }
  if (known.empty()) return std::nullopt;
  auto any = [&](CoverMotion m) {
    return std::any_of(known.begin(), known.end(), [&](const CoverFace* f) { return f->motion == m; });
  };
  CoverMotion motion = any(CoverMotion::Opening)   ? CoverMotion::Opening
                       : any(CoverMotion::Closing) ? CoverMotion::Closing
                       : any(CoverMotion::Open)    ? CoverMotion::Open
                                                   : CoverMotion::Closed;
  std::optional<int> position = known.size() == 1 ? known[0]->position : std::nullopt;
  return CoverFace{known[0]->entity_id, motion, position};
}

std::optional<CoverOp> CoverBoard::tap_op(const CoverFace* face) {
  if (face == nullptr) return std::nullopt;
  switch (face->motion) {
    case CoverMotion::Opening:
    case CoverMotion::Closing: return CoverOp::Stop;
    case CoverMotion::Closed: return CoverOp::Open;
    case CoverMotion::Open: return CoverOp::Close;
    case CoverMotion::Unavailable: return std::nullopt;
  }
  return std::nullopt;
}

// ---- climate ----

int ClimateBoard::Slot::shown_target() const {
  if (drag) return *drag;
  if (pending_target) return pending_target->second;
  return target.value_or(200);
}

ClimateBoard::Slot ClimateBoard::slot_from(const proto::EntityState& entity) {
  Slot slot(to_std(entity.id));
  slot.name = to_std(entity.name);
  slot.mode = to_std(entity.state);
  slot.action = entity.hvac_action ? std::optional<std::string>(to_std(*entity.hvac_action)) : std::nullopt;
  slot.current = entity.current_temperature;
  slot.target = entity.target_temperature;
  slot.unavailable = unavailable_state(to_std(entity.state));
  return slot;
}

void ClimateBoard::apply_snapshot(const std::vector<proto::EntityState>& entities) {
  slots_.clear();
  dragging_.clear();
  for (const proto::EntityState& e : entities) {
    if (e.kind == proto::EntityKind::Climate) slots_.insert_or_assign(to_std(e.id), slot_from(e));
  }
}

void ClimateBoard::apply_delta(const std::vector<proto::EntityState>& entities) {
  for (const proto::EntityState& e : entities) {
    if (e.kind != proto::EntityKind::Climate) continue;
    auto it = slots_.find(to_std(e.id));
    if (it == slots_.end()) it = slots_.emplace(to_std(e.id), slot_from(e)).first;
    Slot& slot = it->second;
    slot.name = to_std(e.name);
    slot.mode = to_std(e.state);
    slot.action = e.hvac_action ? std::optional<std::string>(to_std(*e.hvac_action)) : std::nullopt;
    slot.current = e.current_temperature;
    slot.target = e.target_temperature;
    slot.unavailable = unavailable_state(to_std(e.state));
    if (!dragging_.count(to_std(e.id))) {
      slot.pending_target.reset();
      slot.pending_mode.reset();
    }
  }
}

void ClimateBoard::on_ack(const std::string& request_id, bool ok) {
  if (ok) return;
  for (auto& entry : slots_) {
    Slot& slot = entry.second;
    bool target_hit = slot.pending_target && slot.pending_target->first == request_id;
    bool mode_hit = slot.pending_mode && slot.pending_mode->first == request_id;
    if (!target_hit && !mode_hit) continue;
    if (target_hit) {
      slot.pending_target.reset();
      dragging_.erase(slot.id);
      slot.drag.reset();
    }
    if (mode_hit) slot.pending_mode.reset();
    return;
  }
}

void ClimateBoard::drop_pending() {
  for (auto& entry : slots_) {
    entry.second.pending_target.reset();
    entry.second.pending_mode.reset();
    entry.second.drag.reset();
  }
  dragging_.clear();
}

std::optional<ClimateFace> ClimateBoard::face(const std::string& entity_id) const {
  auto it = slots_.find(entity_id);
  if (it == slots_.end()) return std::nullopt;
  const Slot& slot = it->second;
  ClimateFace out;
  out.entity_id = entity_id;
  out.name = slot.name;
  out.mode = slot.pending_mode ? slot.pending_mode->second : slot.mode;
  out.action = slot.action;
  out.current = slot.current;
  if (slot.drag) {
    out.target = slot.drag;
  } else if (slot.pending_target) {
    out.target = slot.pending_target->second;
  } else {
    out.target = slot.target;
  }
  out.unavailable = slot.unavailable && !slot.pending_target && !slot.pending_mode && !slot.drag;
  return out;
}

std::map<std::string, ClimateFace> ClimateBoard::faces() const {
  std::map<std::string, ClimateFace> out;
  for (const auto& entry : slots_) {
    if (auto f = face(entry.first)) out[entry.first] = *f;
  }
  return out;
}

void ClimateBoard::begin_drag(const std::string& entity_id) {
  auto it = slots_.find(entity_id);
  if (it == slots_.end()) return;
  dragging_.insert(entity_id);
  it->second.drag = it->second.shown_target();
}

void ClimateBoard::preview(const std::string& entity_id, int tenths) {
  if (!dragging_.count(entity_id)) return;
  auto it = slots_.find(entity_id);
  if (it != slots_.end()) it->second.drag = text::climate::snap(tenths);
}

void ClimateBoard::end_drag(const std::string& entity_id) {
  dragging_.erase(entity_id);
  auto it = slots_.find(entity_id);
  if (it != slots_.end()) it->second.drag.reset();
}

proto::Command ClimateBoard::command(const std::string& request_id, const std::string& entity_id,
                                     const std::string& service, json::Value data) {
  return make_command(request_id, entity_id, service, std::move(data));
}

std::optional<proto::Command> ClimateBoard::set_target(const std::string& entity_id, int tenths) {
  auto it = slots_.find(entity_id);
  if (it == slots_.end()) it = slots_.emplace(entity_id, Slot(entity_id)).first;
  Slot& slot = it->second;
  if (slot.unavailable && !slot.pending_target) return std::nullopt;
  int value = text::climate::snap(tenths);
  std::string request_id = "climate-" + std::to_string(++next_id_);
  slot.pending_target = std::make_pair(request_id, value);
  slot.drag.reset();
  dragging_.erase(entity_id);
  json::Value data = json::Value::object();
  data.set("temperature", json::Value::number(value / 10.0));
  return command(request_id, entity_id, "climate.set_temperature", std::move(data));
}

std::optional<proto::Command> ClimateBoard::set_mode(const std::string& entity_id, const std::string& mode) {
  auto it = slots_.find(entity_id);
  if (it == slots_.end()) it = slots_.emplace(entity_id, Slot(entity_id)).first;
  Slot& slot = it->second;
  if (slot.unavailable && !slot.pending_mode) return std::nullopt;
  std::string request_id = "climate-" + std::to_string(++next_id_);
  slot.pending_mode = std::make_pair(request_id, mode);
  json::Value data = json::Value::object();
  data.set("hvac_mode", json::Value::string(mode));
  return command(request_id, entity_id, "climate.set_hvac_mode", std::move(data));
}

}  // namespace fz::client
