#include "doctest/doctest.h"

#include "app.h"
#include "fake_moonraker.h"
#include "guppyscreen.h"
#include "state.h"
#include "ui.h"

#include <mutex>
#include <string>

namespace {
void wait_command(FakeMoonraker &moonraker, const std::string &command) {
  CHECK(app::wait_until([&] {
    auto codes = moonraker.gcodes();
    return !codes.empty() && codes.back() == command;
  }));
}

void open_system() {
  ui::tap_tab(Nav::SETTINGS);
  ui::tap_label("System");
}

lv_obj_t *brightness_dropdown() {
  auto *label = ui::find_label("LED brightness");
  REQUIRE(label != nullptr);
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  return ui::find_in(lv_obj_get_parent(label), &lv_dropdown_class);
}

std::string selected_brightness(lv_obj_t *dd) {
  char buf[5];
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  lv_dropdown_get_selected_str(dd, buf, sizeof(buf));
  return buf;
}

void choose_brightness(lv_obj_t *dd, const char *option) {
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  lv_dropdown_set_selected(dd, lv_dropdown_get_option_index(dd, option));
  lv_event_send(dd, LV_EVENT_VALUE_CHANGED, nullptr);
}
}

TEST_CASE("single LED toggles using saved brightness and actual state") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  app::start(moonraker);
  app::wait_ready(moonraker);
  moonraker.forget_requests();
  ui::tap_label("LED");
  wait_command(moonraker, "SET_LED LED=chamber_led WHITE=0");
  CHECK(ui::find_label("Chamber Led ", ui::Match::Contains) == nullptr);

  moonraker.push_status({{"led chamber_led", {{"color_data", {{0.0, 0.0, 0.0, 0.0}}}}},
                         {"save_variables", {{"variables", {{"led", 25}}}}}});
  REQUIRE(app::wait_until([] {
    return State::get_instance()->get_data_copy("/printer_state/save_variables/variables/led"_json_pointer) == 25;
  }));
  ui::tap_label("LED");
  wait_command(moonraker, "SET_LED LED=chamber_led WHITE=0.25");
  CHECK(moonraker.gcodes().size() == 2);
}

TEST_CASE("quick LED brightness follows Z-Mod and saves directly") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  app::start(moonraker);
  app::wait_ready(moonraker);
  open_system();
  auto *dd = brightness_dropdown();
  REQUIRE(dd != nullptr);
  CHECK(selected_brightness(dd) == "50%");
  moonraker.push_status({{"save_variables", {{"variables", {{"led", 75}}}}}});
  REQUIRE(app::wait_until([&] { return selected_brightness(dd) == "75%"; }));
  moonraker.forget_requests();
  choose_brightness(dd, "70%");
  wait_command(moonraker, "SAVE_VARIABLE VARIABLE=led VALUE=70\nSET_LED LED=chamber_led WHITE=0.7");

  moonraker.push_status({{"led chamber_led", {{"color_data", {{0.0, 0.0, 0.0, 0.0}}}}},
                         {"save_variables", {{"variables", {{"led", 70}}}}}});
  REQUIRE(app::wait_until([&] { return selected_brightness(dd) == "70%" &&
    State::get_instance()->get_data_copy("/printer_state/led chamber_led/color_data/0/3"_json_pointer) == 0.0; }));
  choose_brightness(dd, "80%");
  wait_command(moonraker, "SAVE_VARIABLE VARIABLE=led VALUE=80");

  auto *label = ui::find_label("Quick LED control");
  REQUIRE(label != nullptr);
  lv_obj_t *toggle;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    toggle = ui::find_in(lv_obj_get_parent(label), &lv_switch_class);
  }
  REQUIRE(toggle != nullptr);
  ui::tap(toggle);
  CHECK(ui::find_label("LED brightness") == nullptr);
  ui::tap_tab(Nav::HOME);
  ui::tap_label("LED");
  CHECK(ui::find_label("Chamber Led ", ui::Match::Contains) != nullptr);
}

TEST_CASE("multiple LEDs retain the standard panel") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  auto objects = moonraker.result("printer.objects.list");
  objects["objects"].push_back("led second");
  moonraker.set_result("printer.objects.list", objects);
  auto initial = moonraker.result("printer.objects.subscribe");
  initial["status"]["led second"] = {{"color_data", {{0.0, 0.0, 0.0, 0.0}}}};
  moonraker.set_result("printer.objects.subscribe", initial);
  app::start(moonraker);
  app::wait_ready(moonraker);
  open_system();
  CHECK(ui::find_label("Quick LED control") == nullptr);
  ui::tap_tab(Nav::HOME);
  ui::tap_label("LED");
  CHECK(ui::find_label("Chamber Led ", ui::Match::Contains) != nullptr);
  CHECK(ui::find_label("Second ", ui::Match::Contains) != nullptr);
}
