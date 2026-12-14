#include "fz/ui/settings_view.h"

#include <vector>

#include "fz/ui/painter.h"

namespace fz::ui {

namespace {

constexpr float kPad = 32.0f;
constexpr float kKeyGap = 12.0f;
constexpr float kKeyHeight = 64.0f;

}  // namespace

std::vector<SettingsView::Key> SettingsView::keys() const {
  // Panel is centered, 3 columns of keys: 1-9, then backspace, 0, send; a close
  // key sits in the top right of the panel.
  std::vector<Key> out;
  const float panel_w = 360.0f;
  const float left = (static_cast<float>(screen_w_) - panel_w) / 2.0f;
  const float top = (static_cast<float>(screen_h_) - 560.0f) / 2.0f;
  const float key_w = (panel_w - 2 * kPad - 2 * kKeyGap) / 3.0f;
  const char* digits[3][3] = {{"1", "2", "3"}, {"4", "5", "6"}, {"7", "8", "9"}};
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      Key k;
      k.rect = {left + kPad + static_cast<float>(col) * (key_w + kKeyGap),
                top + 200.0f + static_cast<float>(row) * (kKeyHeight + kKeyGap),
                left + kPad + static_cast<float>(col) * (key_w + kKeyGap) + key_w,
                top + 200.0f + static_cast<float>(row) * (kKeyHeight + kKeyGap) + kKeyHeight};
      k.digit = digits[row][col][0];
      out.push_back(k);
    }
  }
  Key back;
  back.rect = {left + kPad, top + 200.0f + 3.0f * (kKeyHeight + kKeyGap),
               left + kPad + key_w, top + 200.0f + 3.0f * (kKeyHeight + kKeyGap) + kKeyHeight};
  back.action = 1;
  out.push_back(back);
  Key zero;
  zero.rect = {left + kPad + (key_w + kKeyGap), back.rect.top, left + kPad + (key_w + kKeyGap) + key_w,
               back.rect.bottom};
  zero.digit = '0';
  out.push_back(zero);
  Key send;
  send.rect = {left + kPad + 2.0f * (key_w + kKeyGap), back.rect.top,
               left + kPad + 2.0f * (key_w + kKeyGap) + key_w, back.rect.bottom};
  send.action = 2;
  out.push_back(send);
  Key close;
  close.rect = {left + panel_w - kPad - 96.0f, top + kPad, left + panel_w - kPad, top + kPad + 44.0f};
  close.action = 3;
  out.push_back(close);
  return out;
}

bool SettingsView::touch(float x, float y) {
  if (!open_) return false;
  for (const Key& k : keys()) {
    if (x >= k.rect.left && x < k.rect.right && y >= k.rect.top && y < k.rect.bottom) {
      if (k.digit != 0) {
        if (code_.size() < 8) code_.push_back(k.digit);
      } else if (k.action == 1) {
        if (!code_.empty()) code_.pop_back();
      } else if (k.action == 2) {
        if (!code_.empty() && on_send_pair) on_send_pair(code_);
        code_.clear();
      } else if (k.action == 3) {
        close();
      }
      return true;
    }
  }
  // A tap outside the panel closes the overlay.
  const float panel_w = 360.0f;
  const float left = (static_cast<float>(screen_w_) - panel_w) / 2.0f;
  const float top = (static_cast<float>(screen_h_) - 560.0f) / 2.0f;
  if (x < left || x >= left + panel_w || y < top || y >= top + 560.0f) close();
  return true;
}

void SettingsView::draw(Painter& p, const theme::Theme& theme, bool /*night*/) const {
  if (!open_) return;
  const theme::Palette& pal = theme.day;
  const float panel_w = 360.0f;
  const float panel_h = 560.0f;
  const float left = (static_cast<float>(screen_w_) - panel_w) / 2.0f;
  const float top = (static_cast<float>(screen_h_) - panel_h) / 2.0f;
  p.fill({0, 0, static_cast<float>(screen_w_), static_cast<float>(screen_h_)}, 0x000000, 0.55f);
  p.round({left, top, left + panel_w, top + panel_h}, static_cast<float>(theme.shape.radius), pal.surface, 1.0f);
  TextStyle title{theme::Face::Bold, theme.regular.title, Align::Left, 0, pal.text, 1.0f};
  p.text("Einstellungen", left + kPad, top + kPad + 30.0f, title);
  TextStyle close_style{theme::Face::Regular, theme.regular.body, Align::Center, 0, pal.muted, 1.0f};
  p.text("X", left + panel_w - kPad - 48.0f, top + kPad + 30.0f, close_style);
  TextStyle body{theme::Face::Regular, theme.regular.body, Align::Left, 0, pal.text, 1.0f};
  p.text("Hub koppeln", left + kPad, top + kPad + 70.0f, body);
  TextStyle status{theme::Face::Regular, theme.regular.label, Align::Left, 0, pal.muted, 1.0f};
  p.text(status_.empty() ? "Code im Hub-Admin freigeben, dann hier eingeben." : status_,
         left + kPad, top + kPad + 96.0f, status);
  // The typed code.
  p.round({left + kPad, top + 150.0f, left + panel_w - kPad, top + 190.0f}, static_cast<float>(theme.shape.radius_sm),
          pal.surface2, 1.0f);
  TextStyle code_style{theme::Face::Mono, theme.regular.value, Align::Center, 0, pal.accent, 1.0f};
  std::string shown = code_;
  p.text(shown, left + panel_w / 2.0f, top + 178.0f, code_style);
  TextStyle key_style{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.text, 1.0f};
  TextStyle send_style{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.on_accent, 1.0f};
  for (const Key& k : keys()) {
    if (k.action == 2) {
      p.round(k.rect, static_cast<float>(theme.shape.radius_sm), pal.accent, 1.0f);
      p.text("Senden", (k.rect.left + k.rect.right) / 2.0f, (k.rect.top + k.rect.bottom) / 2.0f + 8.0f,
             send_style);
    } else if (k.action == 3) {
      // Close key: only the label above is drawn; the key rect itself stays plain.
    } else {
      p.round(k.rect, static_cast<float>(theme.shape.radius_sm), pal.surface2, 1.0f);
      const char label[2] = {k.action == 1 ? '<' : k.digit, '\0'};
      p.text(label, (k.rect.left + k.rect.right) / 2.0f, (k.rect.top + k.rect.bottom) / 2.0f + 8.0f,
             key_style);
    }
  }
}

bool ConfirmView::touch(float x, float y) {
  if (!open_) return false;
  const float panel_w = 360.0f;
  const float panel_h = 200.0f;
  const float left = (static_cast<float>(screen_w_) - panel_w) / 2.0f;
  const float top = (static_cast<float>(screen_h_) - panel_h) / 2.0f;
  const float key_w = (panel_w - 2 * kPad - kKeyGap) / 2.0f;
  Rect no{left + kPad, top + panel_h - kPad - kKeyHeight, left + kPad + key_w, top + panel_h - kPad};
  Rect yes{left + kPad + key_w + kKeyGap, no.top, left + panel_w - kPad, no.bottom};
  if (x >= no.left && x < no.right && y >= no.top && y < no.bottom) {
    answer(false);
    return true;
  }
  if (x >= yes.left && x < yes.right && y >= yes.top && y < yes.bottom) {
    answer(true);
    return true;
  }
  return true;  // swallow everything else while the dialog is up
}

void ConfirmView::draw(Painter& p, const theme::Theme& theme, bool /*night*/) const {
  if (!open_) return;
  const theme::Palette& pal = theme.day;
  const float panel_w = 360.0f;
  const float panel_h = 200.0f;
  const float left = (static_cast<float>(screen_w_) - panel_w) / 2.0f;
  const float top = (static_cast<float>(screen_h_) - panel_h) / 2.0f;
  p.fill({0, 0, static_cast<float>(screen_w_), static_cast<float>(screen_h_)}, 0x000000, 0.55f);
  p.round({left, top, left + panel_w, top + panel_h}, static_cast<float>(theme.shape.radius), pal.surface, 1.0f);
  TextStyle q{theme::Face::Semi, theme.regular.body, Align::Center, 0, pal.text, 1.0f};
  p.text(question_, left + panel_w / 2.0f, top + 70.0f, q);
  const float key_w = (panel_w - 2 * kPad - kKeyGap) / 2.0f;
  Rect no{left + kPad, top + panel_h - kPad - kKeyHeight, left + kPad + key_w, top + panel_h - kPad};
  Rect yes{left + kPad + key_w + kKeyGap, no.top, left + panel_w - kPad, no.bottom};
  p.round(no, static_cast<float>(theme.shape.radius_sm), pal.surface2, 1.0f);
  p.round(yes, static_cast<float>(theme.shape.radius_sm), pal.critical, 1.0f);
  TextStyle no_style{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.text, 1.0f};
  TextStyle yes_style{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.on_cream, 1.0f};
  p.text("Nein", (no.left + no.right) / 2.0f, (no.top + no.bottom) / 2.0f + 8.0f, no_style);
  p.text("Ja", (yes.left + yes.right) / 2.0f, (yes.top + yes.bottom) / 2.0f + 8.0f, yes_style);
}

}  // namespace fz::ui
