#include "fz/ui/settings_view.h"

#include <algorithm>
#include <vector>

#include "fz/ui/painter.h"

namespace fz::ui {

namespace {

constexpr float kPad = 32.0f;
constexpr float kKeyGap = 12.0f;
constexpr float kKeyHeight = 56.0f;
constexpr float kPanelW = 420.0f;
// Form block above the keypad: title, status, two info rows, slider, two buttons.
constexpr float kFormH = 320.0f;

}  // namespace

Rect SettingsView::panel_rect() const {
  const float panel_h = 2 * kPad + kFormH + (pairing_ ? 4.0f * (kKeyHeight + kKeyGap) + 56.0f : 0.0f);
  const float left = (static_cast<float>(screen_w_) - kPanelW) / 2.0f;
  const float top = (static_cast<float>(screen_h_) - panel_h) / 2.0f;
  return {left, top, left + kPanelW, top + panel_h};
}

Rect SettingsView::slider_track() const {
  const Rect panel = panel_rect();
  const float y = panel.top + kPad + 190.0f;
  return {panel.left + kPad, y, panel.right - kPad, y + 28.0f};
}

Rect SettingsView::code_field() const {
  const Rect panel = panel_rect();
  const float y = panel.top + 2 * kPad + kFormH - 64.0f;
  return {panel.left + kPad, y, panel.right - kPad, y + 44.0f};
}

std::vector<SettingsView::Key> SettingsView::keys() const {
  // Keypad below the form: 3 columns of digits 1-9, then backspace, 0, send; close and the
  // two form buttons are handled separately via their rects.
  std::vector<Key> out;
  const Rect panel = panel_rect();
  const float keypad_top = panel.top + 2 * kPad + kFormH + 48.0f;
  const float key_w = (kPanelW - 2 * kPad - 2 * kKeyGap) / 3.0f;
  const char* digits[3][3] = {{"1", "2", "3"}, {"4", "5", "6"}, {"7", "8", "9"}};
  for (int row = 0; row < 3; ++row) {
    for (int col = 0; col < 3; ++col) {
      Key k;
      k.rect = {panel.left + kPad + static_cast<float>(col) * (key_w + kKeyGap),
                keypad_top + static_cast<float>(row) * (kKeyHeight + kKeyGap),
                panel.left + kPad + static_cast<float>(col) * (key_w + kKeyGap) + key_w,
                keypad_top + static_cast<float>(row) * (kKeyHeight + kKeyGap) + kKeyHeight};
      k.digit = digits[row][col][0];
      out.push_back(k);
    }
  }
  const float last_row = keypad_top + 3.0f * (kKeyHeight + kKeyGap);
  Key back;
  back.rect = {panel.left + kPad, last_row, panel.left + kPad + key_w, last_row + kKeyHeight};
  back.action = 1;
  out.push_back(back);
  Key zero;
  zero.rect = {panel.left + kPad + (key_w + kKeyGap), last_row,
               panel.left + kPad + (key_w + kKeyGap) + key_w, last_row + kKeyHeight};
  zero.digit = '0';
  out.push_back(zero);
  Key send;
  send.rect = {panel.left + kPad + 2.0f * (key_w + kKeyGap), last_row,
               panel.left + kPad + 2.0f * (key_w + kKeyGap) + key_w, last_row + kKeyHeight};
  send.action = 2;
  out.push_back(send);
  return out;
}

// Form buttons: close (top right), Wi-Fi reset and pairing toggle (button row).
static Rect close_rect(const Rect& panel) {
  return {panel.right - kPad - 96.0f, panel.top + kPad, panel.right - kPad, panel.top + kPad + 44.0f};
}
static Rect form_button_rect(const Rect& panel, int index) {
  const float bw = (kPanelW - 2 * kPad - kKeyGap) / 2.0f;
  const float y = panel.top + kPad + 236.0f;
  return {panel.left + kPad + static_cast<float>(index) * (bw + kKeyGap), y,
          panel.left + kPad + static_cast<float>(index) * (bw + kKeyGap) + bw, y + 52.0f};
}

bool SettingsView::touch(float x, float y) {
  if (!open_) return false;
  const Rect panel = panel_rect();
  if (x >= close_rect(panel).left && x < close_rect(panel).right && y >= close_rect(panel).top &&
      y < close_rect(panel).bottom) {
    close();
    return true;
  }
  // Backlight slider: tap sets the level proportionally.
  const Rect slider = slider_track();
  if (x >= slider.left && x < slider.right && y >= slider.top - 8.0f && y < slider.bottom + 8.0f) {
    int percent = static_cast<int>(100.0f * (x - slider.left) / slider.width());
    brightness_ = std::clamp(percent, 5, 100);
    if (on_brightness) on_brightness(brightness_);
    return true;
  }
  const Rect wifi_btn = form_button_rect(panel, 0);
  if (x >= wifi_btn.left && x < wifi_btn.right && y >= wifi_btn.top && y < wifi_btn.bottom) {
    if (on_wifi_reset) on_wifi_reset();
    return true;
  }
  const Rect pair_btn = form_button_rect(panel, 1);
  if (x >= pair_btn.left && x < pair_btn.right && y >= pair_btn.top && y < pair_btn.bottom) {
    pairing_ = !pairing_;
    if (!pairing_) code_.clear();
    return true;
  }
  if (pairing_) {
    if (x >= code_field().left && x < code_field().right && y >= code_field().top &&
        y < code_field().bottom) {
      return true;  // tap on the code field does nothing
    }
    for (const Key& k : keys()) {
      if (x >= k.rect.left && x < k.rect.right && y >= k.rect.top && y < k.rect.bottom) {
        if (k.digit != 0) {
          if (code_.size() < 8) code_.push_back(k.digit);
        } else if (k.action == 1) {
          if (!code_.empty()) code_.pop_back();
        } else if (k.action == 2) {
          if (!code_.empty() && on_send_pair) on_send_pair(code_);
          code_.clear();
        }
        return true;
      }
    }
  }
  // A tap outside the panel closes the overlay.
  if (x < panel.left || x >= panel.right || y < panel.top || y >= panel.bottom) close();
  return true;
}

void SettingsView::draw(Painter& p, const theme::Theme& theme, bool /*night*/) const {
  if (!open_) return;
  const theme::Palette& pal = theme.day;
  const Rect panel = panel_rect();
  p.fill({0, 0, static_cast<float>(screen_w_), static_cast<float>(screen_h_)}, 0x000000, 0.55f);
  p.round(panel, static_cast<float>(theme.shape.radius), pal.surface, 1.0f);
  TextStyle title{theme::Face::Bold, theme.regular.title, Align::Left, 0, pal.text, 1.0f};
  p.text("Einstellungen", panel.left + kPad, panel.top + kPad + 30.0f, title);
  TextStyle close_style{theme::Face::Regular, theme.regular.body, Align::Center, 0, pal.muted, 1.0f};
  const Rect cr = close_rect(panel);
  p.text("X", (cr.left + cr.right) / 2.0f, (cr.top + cr.bottom) / 2.0f + 8.0f, close_style);

  TextStyle body{theme::Face::Regular, theme.regular.body, Align::Left, 0, pal.text, 1.0f};
  TextStyle muted{theme::Face::Regular, theme.regular.label, Align::Left, 0, pal.muted, 1.0f};
  float y = panel.top + kPad + 74.0f;
  p.text("Frame-ID: " + (frame_id_.empty() ? std::string("(leer)") : frame_id_), panel.left + kPad, y, body);
  y += 30.0f;
  p.text("Hub: " + (hub_url_.empty() ? std::string("per mDNS") : hub_url_), panel.left + kPad, y, body);

  // Backlight slider.
  y = panel.top + kPad + 130.0f;
  p.text("Helligkeit", panel.left + kPad, y, body);
  const Rect slider = slider_track();
  p.round(slider, static_cast<float>(theme.shape.radius_sm), pal.surface2, 1.0f);
  const float fill_w = slider.width() * static_cast<float>(brightness_) / 100.0f;
  if (fill_w > 0) {
    p.round({slider.left, slider.top, slider.left + fill_w, slider.bottom},
            static_cast<float>(theme.shape.radius_sm), pal.accent, 1.0f);
  }
  TextStyle pct{theme::Face::Semi, theme.regular.label, Align::Right, 0, pal.text, 1.0f};
  p.text(std::to_string(brightness_) + " %", slider.right, slider.top + 24.0f, pct);

  // Status line (pairing state), then the two form buttons.
  p.text(status_.empty() ? "Code im Hub-Admin freigeben, dann hier eingeben." : status_,
         panel.left + kPad, panel.top + kPad + 210.0f, muted);
  const Rect wifi_btn = form_button_rect(panel, 0);
  const Rect pair_btn = form_button_rect(panel, 1);
  TextStyle btn{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.text, 1.0f};
  p.round(wifi_btn, static_cast<float>(theme.shape.radius_sm), pal.surface2, 1.0f);
  p.text("WLAN zurücksetzen", (wifi_btn.left + wifi_btn.right) / 2.0f, (wifi_btn.top + wifi_btn.bottom) / 2.0f + 8.0f, btn);
  p.round(pair_btn, static_cast<float>(theme.shape.radius_sm), pairing_ ? pal.accent : pal.surface2, 1.0f);
  p.text(pairing_ ? "Fertig" : "Koppeln…", (pair_btn.left + pair_btn.right) / 2.0f,
         (pair_btn.top + pair_btn.bottom) / 2.0f + 8.0f, btn);

  if (pairing_) {
    // The typed code.
    const Rect cf = code_field();
    p.round(cf, static_cast<float>(theme.shape.radius_sm), pal.surface2, 1.0f);
    TextStyle code_style{theme::Face::Mono, theme.regular.value, Align::Center, 0, pal.accent, 1.0f};
    p.text(code_, (cf.left + cf.right) / 2.0f, (cf.top + cf.bottom) / 2.0f + 8.0f, code_style);
    TextStyle key_style{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.text, 1.0f};
    TextStyle send_style{theme::Face::Semi, theme.regular.button, Align::Center, 0, pal.on_accent, 1.0f};
    for (const Key& k : keys()) {
      if (k.action == 2) {
        p.round(k.rect, static_cast<float>(theme.shape.radius_sm), pal.accent, 1.0f);
        p.text("Senden", (k.rect.left + k.rect.right) / 2.0f, (k.rect.top + k.rect.bottom) / 2.0f + 8.0f,
               send_style);
      } else {
        p.round(k.rect, static_cast<float>(theme.shape.radius_sm), pal.surface2, 1.0f);
        const char label[2] = {k.action == 1 ? '<' : k.digit, '\0'};
        p.text(label, (k.rect.left + k.rect.right) / 2.0f, (k.rect.top + k.rect.bottom) / 2.0f + 8.0f,
               key_style);
      }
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
