#include "fz/controls.h"

#include "fz/psram_alloc.h"

#include <algorithm>

namespace fz::client {

namespace {
int clamp_int(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }
bool is_unavailable(const std::string& state) { return state == "unavailable" || state == "unknown"; }
}  // namespace

bool TileBoard::Slot::shown_on() const {
  if (drag) return *drag > 0;
  if (pending) return pending->on;
  if (unavailable) return false;
  return confirmed_on;
}

int TileBoard::Slot::shown_brightness() const {
  if (!shown_on()) return 0;
  if (drag) return *drag;
  if (pending && pending->brightness) return *pending->brightness;
  return confirmed_brightness.value_or(kFullBrightness);
}

void TileBoard::apply_template(const model::FrameTemplate& tmpl) {
  std::set<std::string> wanted;
  for (const model::PageSpec& page : tmpl.pages) {
    for (const model::WidgetSpec& widget : page.widgets) {
      if (widget.kind != "light" && widget.kind != "switch" && widget.kind != "room") continue;
      const std::string* id = widget.entity.single();
      if (id == nullptr) continue;
      wanted.insert(*id);
      Slot& slot = slots_[*id];
      if (widget.wants_dimmer()) slot.marked_dimmer = true;
    }
  }
  for (auto it = slots_.begin(); it != slots_.end();) {
    if (!wanted.count(it->first)) {
      dragging_.erase(it->first);
      it = slots_.erase(it);
    } else {
      ++it;
    }
  }
}

void TileBoard::apply_snapshot(const std::vector<proto::EntityState>& entities) {
  std::map<std::string, const proto::EntityState*> by_id;
  for (const proto::EntityState& e : entities) by_id[to_std(e.id)] = &e;
  for (auto& entry : slots_) {
    Slot& slot = entry.second;
    auto found = by_id.find(entry.first);
    const proto::EntityState* entity = found == by_id.end() ? nullptr : found->second;
    slot.confirmed_on = entity != nullptr && entity->state == "on";
    slot.confirmed_brightness = entity != nullptr ? entity->brightness : std::nullopt;
    slot.unavailable = entity != nullptr && is_unavailable(to_std(entity->state));
    if (entity != nullptr && entity->brightness) slot.saw_brightness = true;
    slot.pending.reset();
    slot.drag.reset();
  }
  dragging_.clear();
}

void TileBoard::apply_delta(const std::vector<proto::EntityState>& entities) {
  for (const proto::EntityState& entity : entities) {
    auto it = slots_.find(to_std(entity.id));
    if (it == slots_.end()) continue;
    Slot& slot = it->second;
    slot.confirmed_on = entity.state == "on";
    slot.confirmed_brightness = entity.brightness;
    slot.unavailable = is_unavailable(to_std(entity.state));
    if (entity.brightness) slot.saw_brightness = true;
    if (!dragging_.count(to_std(entity.id))) slot.pending.reset();
  }
}

void TileBoard::on_ack(const std::string& request_id, bool ok) {
  if (ok) return;
  for (auto& entry : slots_) {
    Slot& slot = entry.second;
    if (slot.pending && slot.pending->request_id == request_id) {
      slot.pending.reset();
      if (dragging_.erase(slot.entity_id) > 0) slot.drag.reset();
      return;
    }
  }
}

void TileBoard::drop_pending() {
  for (auto& entry : slots_) {
    entry.second.pending.reset();
    entry.second.drag.reset();
  }
  dragging_.clear();
}

std::optional<ControlFace> TileBoard::face(const model::WidgetSpec& widget) const {
  if (widget.kind != "light" && widget.kind != "switch" && widget.kind != "room") return std::nullopt;
  const std::string* id = widget.entity.single();
  if (id == nullptr) return std::nullopt;
  auto it = slots_.find(*id);
  if (it == slots_.end()) return std::nullopt;
  const Slot& slot = it->second;
  ControlFace out;
  out.entity_id = *id;
  bool dimmable = widget.kind == "light" || widget.kind == "room";
  out.dimmer = dimmable && (widget.wants_dimmer() || slot.marked_dimmer || slot.saw_brightness);
  out.on = slot.shown_on();
  out.brightness = slot.shown_brightness();
  out.unavailable = slot.unavailable && !slot.pending && !slot.drag;
  return out;
}

std::map<std::string, ControlFace> TileBoard::faces(const model::FrameTemplate* tmpl) const {
  std::map<std::string, ControlFace> out;
  if (tmpl == nullptr) return out;
  for (const model::PageSpec& page : tmpl->pages) {
    for (const model::WidgetSpec& widget : page.widgets) {
      if (auto shown = face(widget)) out[model::widget_key(page.id, widget.id)] = *shown;
    }
  }
  return out;
}

const char* TileBoard::domain_of(const std::string& kind) {
  if (kind == "light" || kind == "room") return "light";
  if (kind == "switch") return "switch";
  return nullptr;
}

std::optional<proto::Command> TileBoard::toggle(const model::WidgetSpec& widget) {
  const char* domain = domain_of(widget.kind);
  if (domain == nullptr) return std::nullopt;
  const std::string* id = widget.entity.single();
  if (id == nullptr) return std::nullopt;
  auto it = slots_.find(*id);
  if (it == slots_.end()) return std::nullopt;
  Slot& slot = it->second;
  if (slot.unavailable && !slot.pending) return std::nullopt;
  bool next_on = !slot.shown_on();
  dragging_.erase(*id);
  slot.drag.reset();
  bool dimmable = widget.kind == "light" || widget.kind == "room";
  bool dimmer = dimmable && (widget.wants_dimmer() || slot.marked_dimmer || slot.saw_brightness);
  std::optional<int> brightness;
  if (dimmer && next_on) brightness = clamp_int(slot.confirmed_brightness.value_or(kFullBrightness), 1, kFullBrightness);
  return remember(slot, *id, domain, next_on, brightness, brightness.has_value());
}

void TileBoard::begin_drag(const std::string& entity_id) {
  auto it = slots_.find(entity_id);
  if (it == slots_.end()) return;
  Slot& slot = it->second;
  if (!slot.saw_brightness && !slot.marked_dimmer) return;
  dragging_.insert(entity_id);
  slot.entity_id = entity_id;
  slot.drag = slot.shown_brightness();
}

void TileBoard::preview(const std::string& entity_id, int brightness) {
  auto it = slots_.find(entity_id);
  if (it == slots_.end() || !dragging_.count(entity_id)) return;
  it->second.drag = clamp_int(brightness, 0, kFullBrightness);
}

void TileBoard::end_drag(const std::string& entity_id) {
  dragging_.erase(entity_id);
  auto it = slots_.find(entity_id);
  if (it != slots_.end()) it->second.drag.reset();
}

std::optional<proto::Command> TileBoard::commit_brightness(const std::string& entity_id, int brightness) {
  auto it = slots_.find(entity_id);
  if (it == slots_.end()) return std::nullopt;
  Slot& slot = it->second;
  if (!slot.saw_brightness && !slot.marked_dimmer) return std::nullopt;
  int level = clamp_int(brightness, 0, kFullBrightness);
  return remember(slot, entity_id, "light", level > 0, level, level > 0);
}

proto::Command TileBoard::remember(Slot& slot, const std::string& entity_id, const std::string& domain,
                                   bool on, std::optional<int> brightness, bool include_brightness) {
  std::string request_id = "tile-" + std::to_string(++next_id_);
  slot.entity_id = entity_id;
  slot.pending = Pending{request_id, on, brightness};
  proto::Command command;
  command.request_id = request_id;
  command.name = proto::kCallService;
  command.entity_id = entity_id;
  command.service = domain + (on ? ".turn_on" : ".turn_off");
  command.data = json::Value::object();
  if (include_brightness && brightness) command.data.set("brightness", json::Value::integer(*brightness));
  return command;
}

int TileBoard::percent(int brightness) {
  return (clamp_int(brightness, 0, kFullBrightness) * 100 + 127) / kFullBrightness;
}

int TileBoard::from_percent(int percent) {
  return (clamp_int(percent, 0, 100) * kFullBrightness + 50) / 100;
}

std::optional<int> SliderThrottle::on_move(std::int64_t now_ms, int value) {
  if (have_sent_ && now_ms - last_sent_at_ < interval_ms_) return std::nullopt;
  have_sent_ = true;
  last_sent_at_ = now_ms;
  return value;
}

int SliderThrottle::on_release(std::int64_t now_ms, int value) {
  have_sent_ = true;
  last_sent_at_ = now_ms;
  return value;
}

}  // namespace fz::client
