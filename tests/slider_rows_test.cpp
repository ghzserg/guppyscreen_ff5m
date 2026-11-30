// The Retract and Limits screens (Tune > Retract, Tune > Limits): four rows
// of sliders that fit on the screen without a scrollbar, a line between the
// rows and none under the last one. Limits' fourth row is Minimum Cruise
// Ratio (Klipper 0.12) or Acceleration to Deceleration (older Klipper).

#include "doctest/doctest.h"

#include "app.h"
#include "fake_moonraker.h"
#include "ui.h"

#include "guppyscreen.h"

#include <fstream>
#include <mutex>
#include <string>

namespace {

struct Screen {
  const char *button, *first_row, *last_row;
};

const Screen RETRACT = {"Retract", "Retract Length", "Unretract Speed"};
// The fixture's Klipper has minimum_cruise_ratio: its row is last.
const Screen LIMITS = {"Limits", "Velocity (mm/s)", "Minimum Cruise Ratio"};

void open(FakeMoonraker &moonraker, const Screen &s) {
  app::start(moonraker);
  app::wait_ready(moonraker);
  ui::tap_tab(Nav::TUNE);
  ui::tap_label(s.button);
  app::settle(moonraker);
}

// Строка с заголовком над ползунком и кнопкой сброса слева.
lv_obj_t *row(const char *title) {
  lv_obj_t *r = ui::find_label(std::string(title) + " ", ui::Match::Contains);
  REQUIRE_MESSAGE(r != nullptr, std::string(title) << " not shown: " << ui::dump_screen());
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  return lv_obj_get_parent(lv_obj_get_parent(lv_obj_get_parent(r)));
}

void check_fits(const Screen &s) {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open(moonraker, s);
  lv_obj_t *last = row(s.last_row);
  CHECK(ui::find_label("Reset") == nullptr);
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  lv_obj_update_layout(lv_scr_act());
  lv_area_t a;
  lv_obj_get_coords(last, &a);
  lv_coord_t screen = lv_obj_get_height(lv_scr_act());
  INFO("last row " << a.y1 << ".." << a.y2 << ", screen height " << screen);
  CHECK(a.y2 < screen);
  CHECK(lv_obj_get_scroll_bottom(lv_obj_get_parent(last)) <= 0);
  CHECK_FALSE(lv_obj_has_flag(lv_obj_get_parent(last), LV_OBJ_FLAG_SCROLLABLE));  // no scrollbar
  lv_obj_t *list = lv_obj_get_parent(last);
  lv_coord_t bottom = -1;
  unsigned visible = 0;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(list); ++i) {
    lv_obj_t *r = lv_obj_get_child(list, i);
    if (lv_obj_has_flag(r, LV_OBJ_FLAG_HIDDEN)) continue;
    ++visible;
    lv_area_t bounds, header, slider, reset;
    lv_obj_get_coords(r, &bounds);
    CHECK(bounds.y1 > bottom);
    bottom = bounds.y2;
    lv_obj_t *controls = lv_obj_get_child(r, 0);
    lv_obj_t *center = lv_obj_get_child(controls, 1);
    // Ширина должна составлять 75% строки, а не 75 пикселей.
    CHECK(lv_obj_get_width(center) >= lv_obj_get_content_width(controls) * 74 / 100);
    CHECK(lv_obj_get_width(center) <= lv_obj_get_content_width(controls) * 76 / 100);
    lv_obj_t *heading = lv_obj_get_child(center, 0);
    lv_obj_get_coords(heading, &header);
    lv_obj_get_coords(lv_obj_get_child(center, 1), &slider);
    lv_obj_get_coords(lv_obj_get_child(controls, 0), &reset);
    CHECK(header.y2 < slider.y1);
    CHECK(lv_obj_get_width(heading) == lv_obj_get_content_width(center));
    CHECK(lv_label_get_long_mode(heading) == LV_LABEL_LONG_WRAP);
    lv_point_t text_size;
    lv_txt_get_size(&text_size, lv_label_get_text(heading),
                    lv_obj_get_style_text_font(heading, 0),
                    lv_obj_get_style_text_letter_space(heading, 0),
                    lv_obj_get_style_text_line_space(heading, 0),
                    lv_obj_get_content_width(heading), LV_TEXT_FLAG_NONE);
    CHECK(text_size.y <= lv_obj_get_content_height(heading));
    CHECK(reset.x2 < slider.x1);
    CHECK(lv_obj_has_flag(lv_obj_get_child(controls, 2), LV_OBJ_FLAG_HIDDEN));
  }
  CHECK(visible == 4);
}

// On the open screen `s`.
void check_no_line_under_last(const Screen &s) {
  auto line_below = [](lv_obj_t *r) {
    return lv_obj_get_style_border_width(r, 0) > 0 && lv_obj_get_style_border_opa(r, 0) > LV_OPA_TRANSP
        && (lv_obj_get_style_border_side(r, 0) & LV_BORDER_SIDE_BOTTOM);
  };
  lv_obj_t *first = row(s.first_row), *last = row(s.last_row);
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  CHECK(line_below(first));
  CHECK_FALSE(line_below(last));
  // Still in line with the other rows.
  lv_obj_update_layout(lv_scr_act());
  lv_area_t f, l;
  lv_obj_get_coords(first, &f);
  lv_obj_get_coords(last, &l);
  CHECK(l.x1 == f.x1);
}

void check_reset(const Screen &s, const char *gcode) {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open(moonraker, s);
  lv_obj_t *first = row(s.first_row);
  lv_obj_t *reset;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    reset = lv_obj_get_child(lv_obj_get_child(first, 0), 0);
  }
  ui::tap(reset);
  CHECK(app::wait_until([&] {
    return !moonraker.gcodes().empty() && moonraker.gcodes().back() == gcode;
  }));
}

}  // namespace

TEST_CASE("the Retract reset icon sends the configured default") {
  check_reset(RETRACT, "SET_RETRACTION RETRACT_LENGTH=0.8");
}
TEST_CASE("the Limits reset icon sends the configured default") {
  check_reset(LIMITS, "SET_VELOCITY_LIMIT VELOCITY=600");
}
TEST_CASE("the Retract screen fits its four rows on the screen") { check_fits(RETRACT); }
TEST_CASE("the Limits screen fits its four rows on the screen") { check_fits(LIMITS); }
TEST_CASE("the Retract screen has no line under its last row") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open(moonraker, RETRACT);
  check_no_line_under_last(RETRACT);
}

TEST_CASE("the Limits screen has no line under its last row") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open(moonraker, LIMITS);
  check_no_line_under_last(LIMITS);
}

TEST_CASE("Limits shows Minimum Cruise Ratio when Klipper has it") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open(moonraker, LIMITS);
  REQUIRE(ui::find_label("Minimum Cruise Ratio ", ui::Match::Contains) != nullptr);
  CHECK(ui::find_label("Acceleration to Deceleration (mm/s2) ", ui::Match::Contains) == nullptr);
}

TEST_CASE("Limits shows Acceleration to Deceleration when Klipper has it") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  json fixture = json::parse(std::ifstream(app::fixture("ad5m_basic.json")));
  json subscribe = fixture["printer.objects.subscribe"];
  // An older Klipper: max_accel_to_decel, no minimum_cruise_ratio.
  subscribe["status"]["toolhead"].erase("minimum_cruise_ratio");
  subscribe["status"]["configfile"]["settings"]["printer"].erase("minimum_cruise_ratio");
  subscribe["status"]["toolhead"]["max_accel_to_decel"] = 10000.0;
  moonraker.set_result("printer.objects.subscribe", subscribe);
  open(moonraker, LIMITS);
  CHECK(ui::find_label("Minimum Cruise Ratio ", ui::Match::Contains) == nullptr);
  check_no_line_under_last({"Limits", "Velocity (mm/s)", "Acceleration to Deceleration (mm/s2)"});
}
