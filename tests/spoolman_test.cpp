#include "doctest/doctest.h"
#include "app.h"
#include "fake_moonraker.h"
#include "ui.h"
#include "guppyscreen.h"

#include <mutex>
#include <string>

namespace {

void setup_spools(FakeMoonraker &moonraker, bool afc) {
  auto info = moonraker.result("server.info");
  info["components"].push_back("spoolman");
  moonraker.set_result("server.info", info);
  moonraker.set_result("server.spoolman.get_spool_id", {{"spool_id", nullptr}});
  moonraker.set_result("server.spoolman.proxy", {{"response", json::array({
    {{"id", 43}, {"archived", false}, {"remaining_weight", 325}, {"remaining_length", 110000},
     {"filament", {{"name", "Blue"}, {"material", "PETG"}, {"color_hex", "3399FF"}}}},
    {{"id", 58}, {"archived", false}, {"remaining_weight", 700}, {"remaining_length", 230000},
     {"filament", {{"name", "Red"}, {"material", "PLA"}, {"color_hex", "D04040"}}}},
    {{"id", 64}, {"archived", false}, {"remaining_weight", 580}, {"remaining_length", 190000},
     {"filament", {{"name", "Orange PETG"}, {"material", "PETG"}, {"color_hex", "FF8800"}, {"vendor", {{"name", "Generic"}}}}}},
    {{"id", 72}, {"archived", false}, {"remaining_weight", 450}, {"remaining_length", 150000},
     {"filament", {{"name", "Green PLA"}, {"material", "PLA"}, {"color_hex", "00AA66"}, {"vendor", {{"name", "Generic"}}}}}}
  })}});
  if (!afc) return;
  auto objects = moonraker.result("printer.objects.list");
  auto initial = moonraker.result("printer.objects.subscribe");
  objects["objects"].push_back("AFC");
  initial["status"]["AFC"]["lanes"] = json::array();
  for (int i = 1; i <= 5; ++i) {
    auto lane = "lane" + std::to_string(i);
    objects["objects"].push_back("AFC_lane " + lane);
    initial["status"]["AFC"]["lanes"].push_back(lane);
    initial["status"]["AFC_lane " + lane] = {{"load", i == 2}, {"prep", i == 2},
        {"spool_id", i == 2 ? json(43) : json()}};
  }
  moonraker.set_result("printer.objects.list", objects);
  moonraker.set_result("printer.objects.subscribe", initial);
}

void open_spoolman(FakeMoonraker &moonraker) {
  app::wait_ready(moonraker);
  ui::tap_tab(Nav::HOME);
  ui::tap_label("Extrude");
  ui::tap_label("Spoolman");
  REQUIRE(app::wait_until([] { return ui::table_has_row("58"); }));
  app::settle(moonraker);
  auto *archive = ui::find_shown(&lv_switch_class);
  auto *refresh = ui::find_label(LV_SYMBOL_REFRESH);
  auto *table = ui::find_shown(&lv_table_class);
  REQUIRE(archive != nullptr);
  REQUIRE(refresh != nullptr);
  REQUIRE(table != nullptr);
  const auto table_area = ui::coords(table);
  CHECK(ui::coords(archive).y2 < table_area.y1);
  auto archive_checked = [&] {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    return lv_obj_has_state(archive, LV_STATE_CHECKED);
  };
  ui::tap(archive);
  CHECK(archive_checked());
  ui::tap(archive);
  CHECK_FALSE(archive_checked());
  CHECK(ui::coords(refresh).y2 < table_area.y1);
  CHECK(lv_area_get_height(&table_area) > 350);
  const auto archive_area = ui::coords(archive);
  CHECK(lv_area_get_height(&archive_area) >= 48);
  lv_area_t refresh_area;
  int rows_height = 0, content_height = 0, row_count = 0;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    lv_obj_get_coords(lv_obj_get_parent(refresh), &refresh_area);
    auto *data = reinterpret_cast<lv_table_t *>(table);
    row_count = lv_table_get_row_cnt(table);
    if (row_count >= 5)
      for (int i = 0; i < 5; ++i) rows_height += data->row_h[i];
    content_height = lv_obj_get_content_height(table);
  }
  CHECK(lv_area_get_height(&refresh_area) >= 60);
  REQUIRE(row_count >= 5);
  CHECK(rows_height <= content_height);
  const int count = moonraker.request_count("server.spoolman.proxy");
  ui::tap(refresh);
  REQUIRE(app::wait_until([&] { return moonraker.request_count("server.spoolman.proxy") > count; }));
  app::settle(moonraker);
}

std::string options(lv_obj_t *dropdown) {
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  return lv_dropdown_get_options(dropdown);
}

void confirm(bool yes) {
  REQUIRE(app::wait_until([] { return ui::find_shown(&lv_btnmatrix_class) != nullptr; }));
  auto *buttons = ui::find_shown(&lv_btnmatrix_class);
  std::string cancel, ok;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    cancel = lv_btnmatrix_get_btn_text(buttons, 0);
    ok = lv_btnmatrix_get_btn_text(buttons, 1);
  }
  REQUIRE(cancel == "Cancel");
  REQUIRE(ok == "OK");
  auto area = ui::coords(buttons);
  ui::tap_at(area.x1 + lv_area_get_width(&area) * (yes ? 3 : 1) / 4,
             (area.y1 + area.y2) / 2);
}

}

TEST_CASE("Spoolman assigns an empty AFC lane and follows confirmed status") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  setup_spools(moonraker, true);
  app::start(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));
  open_spoolman(moonraker);
  auto *dropdown = ui::find_shown(&lv_dropdown_class);
  REQUIRE(dropdown != nullptr);
  CHECK(options(dropdown).find("S1: --") != std::string::npos);
  CHECK(options(dropdown).find("S2: #43 PETG 325 g") != std::string::npos);
  CHECK(options(dropdown).find("S5: --") != std::string::npos);

  const auto dropdown_area = ui::coords(dropdown);
  CHECK(lv_area_get_height(&dropdown_area) >= 60);
  auto *id_label_initial = ui::find_label("ID");
  auto *clear_label = ui::find_label(LV_SYMBOL_CLOSE);
  REQUIRE(id_label_initial != nullptr);
  REQUIRE(clear_label != nullptr);
  lv_area_t id_area, clear_area;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    lv_obj_get_coords(lv_obj_get_parent(id_label_initial), &id_area);
    lv_obj_get_coords(lv_obj_get_parent(clear_label), &clear_area);
  }
  CHECK(lv_area_get_height(&id_area) >= 60);
  CHECK(lv_area_get_width(&id_area) >= 60);
  CHECK(lv_area_get_height(&clear_area) >= 60);

  ui::tap(dropdown);
  lv_obj_t *list;
  lv_area_t label_area;
  int pitch = 0, font_height = 0;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    list = lv_dropdown_get_list(dropdown);
    auto *label = lv_obj_get_child(list, 0);
    lv_obj_update_layout(list);
    lv_obj_get_coords(label, &label_area);
    font_height = lv_font_get_line_height(lv_obj_get_style_text_font(label, LV_PART_MAIN));
    pitch = font_height + lv_obj_get_style_text_line_space(label, LV_PART_MAIN);
  }
  CHECK(ui::is_shown(list));
  CHECK(pitch >= 50);
  ui::tap_at(label_area.x1 + 10, label_area.y1 + 3 * pitch + font_height / 2);
  auto selected_lane = [&] {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    return lv_dropdown_get_selected(dropdown);
  };
  CHECK(selected_lane() == 3);
  ui::tap(dropdown);
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    lv_obj_update_layout(list);
    lv_obj_get_coords(lv_obj_get_child(list, 0), &label_area);
  }
  ui::tap_at(label_area.x1 + 10, label_area.y1 + font_height / 2);
  REQUIRE(selected_lane() == 0);

  ui::tap_label("ID");
  ui::enter_on_numpad("58");
  confirm(false);
  CHECK(moonraker.gcodes().empty());

  ui::tap_label("ID");
  ui::enter_on_numpad("58");
  confirm(true);
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 1; }));
  CHECK(moonraker.gcodes().back() == "SET_SPOOL_ID LANE=lane1 SPOOL_ID=58");
  CHECK(moonraker.request_count("server.spoolman.post_spool_id") == 0);
  app::settle(moonraker);
  moonraker.push_status({{"AFC_lane lane1", {{"spool_id", 58}}}});
  REQUIRE(app::wait_until([&] { return options(dropdown).find("S1: #58 PLA 700 g") != std::string::npos; }));
  moonraker.push_status({{"AFC_lane lane1", {{"spool_id", nullptr}}}});
  REQUIRE(app::wait_until([&] { return options(dropdown).find("S1: --") != std::string::npos; }));

  auto *id_label = ui::find_label("ID");
  REQUIRE(id_label != nullptr);
  ui::tap(id_label);
  ui::enter_on_numpad("58");
  moonraker.push_status({{"print_stats", {{"state", "printing"}}}});
  REQUIRE(app::wait_until([] {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    return Nav::get().active() == Nav::PRINT;
  }));
  confirm(true);
  CHECK(moonraker.gcodes().size() == 1);

  // Старт печати закрывает Spoolman и открывает вкладку Print.
  // Проверяем блокировку после повторного открытия экрана.
  ui::tap_tab(Nav::HOME);
  ui::tap_label("Extrude");
  ui::tap_label("Spoolman");
  REQUIRE(app::wait_until([] { return ui::find_shown(&lv_dropdown_class) != nullptr; }));
  auto id_disabled = [&] {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    return lv_obj_has_state(lv_obj_get_parent(id_label), LV_STATE_DISABLED);
  };
  REQUIRE(app::wait_until(id_disabled));
  ui::tap(id_label);
  CHECK(moonraker.gcodes().size() == 1);

  moonraker.push_status({{"print_stats", {{"state", "paused"}}}});
  REQUIRE(app::wait_until([&] { return !id_disabled(); }));
  ui::tap_label("ID");
  ui::enter_on_numpad("58");
  confirm(true);
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 2; }));
  CHECK(moonraker.gcodes().back() == "SET_SPOOL_ID LANE=lane1 SPOOL_ID=58");
}

TEST_CASE("Spoolman on AD5M keeps the global active spool interface") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  setup_spools(moonraker, false);
  app::start(moonraker);
  open_spoolman(moonraker);
  CHECK(ui::find_shown(&lv_dropdown_class) == nullptr);
  CHECK(moonraker.gcodes().empty());
}

TEST_CASE("Spoolman absent does not make Spoolman requests") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  app::start(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  app::wait_ready(moonraker);
  ui::tap_tab(Nav::HOME);
  ui::tap_label("Extrude");
  ui::tap_label("Spoolman");
  app::settle(moonraker);
  CHECK(moonraker.request_count("server.spoolman.proxy") == 0);
  CHECK(moonraker.request_count("server.spoolman.get_spool_id") == 0);
  CHECK(ui::find_shown(&lv_dropdown_class) == nullptr);
}
