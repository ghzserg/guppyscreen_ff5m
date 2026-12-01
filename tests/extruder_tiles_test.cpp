// The extruder screen shows the nozzles' tiles, like Home's, instead of the
// extruder line. With several nozzles (C5 Pro) they replace the T0-T3 buttons:
// a tap selects the nozzle, the active one has a blue background. With one
// nozzle (AD5M, AD5X) there is nothing to select; the AD5X keeps its T0-T3
// buttons (four tools on one nozzle).
// Цветные полоски под соплами такие же, как на Home и PID.

#include "doctest/doctest.h"

#include "app.h"
#include "fake_moonraker.h"
#include "ui.h"

#include "guppyscreen.h"
#include "nav.h"
#include "sensor_container.h"

#include <algorithm>
#include <cstdlib>
#include <fstream>
#include <mutex>
#include <utility>
#include <vector>

using ui::tile;
using ui::tile_and_icon;

namespace {

// Start with `config_patch` (e.g. app::zmod_sensors(...)) and open Extrude.
void open_extruder_screen(FakeMoonraker &moonraker, const json &config_patch = json::object()) {
  app::start(moonraker, config_patch);
  app::wait_ready(moonraker);
  ui::tap_label("Extrude");
  // The screen sets itself up on the first status update; the printer sends
  // them all the time.
  moonraker.push_status({{"extruder", {{"temperature", 30.0}}}});
  app::settle(moonraker);
}

bool has_stripe(lv_obj_t *obj) {
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  return lv_obj_get_style_border_width(obj, 0) > 0 && lv_obj_get_style_border_opa(obj, 0) > LV_OPA_TRANSP;
}

bool is_blue(lv_obj_t *obj) { return ui::has_bg(obj, LV_PALETTE_BLUE); }

// Whether T0-T3 buttons are shown (on top: other screens behind have some too).
bool tools_buttons_visible() { return ui::any_shown(ui::btnmatrices("T0")); }

}  // namespace

TEST_CASE("the C5 Pro extruder screen shows a tile per nozzle with its temperatures") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  moonraker.push_status({{"extruder2", {{"temperature", 187.0}, {"target", 210.0}}}});
  app::settle(moonraker);

  auto t2 = ui::row_texts("T2");
  INFO("T2 tile: " << ui::join(t2));
  CHECK(std::find(t2.begin(), t2.end(), "187") != t2.end());
  CHECK(std::find(t2.begin(), t2.end(), "210") != t2.end());
  for (const char *t : {"T0", "T1", "T3"}) CHECK(ui::find_label(t) != nullptr);
  for (const char *t : {"T0", "T1", "T2", "T3"}) CHECK(has_stripe(tile(t)));
  // No single extruder line and no T0-T3 buttons.
  CHECK(ui::find_label("Extruder") == nullptr);
  CHECK_FALSE(tools_buttons_visible());
  auto last_tool = ui::coords(tile("T3"));
  auto remove = ui::coords(tile("Remove"));
  CHECK_FALSE(has_stripe(tile("Remove")));
  CHECK(remove.x1 > last_tool.x2);
  CHECK(remove.y1 == last_tool.y1);
  CHECK(remove.y2 == last_tool.y2);
}

// Нажатие на плитку сразу отправляет команду переключения инструмента.
TEST_CASE("a tap on a C5 Pro nozzle tile selects and switches the tool immediately") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  CHECK(is_blue(tile("T0")));  // active_tool_id 0 in the fixture
  CHECK_FALSE(is_blue(tile("T2")));
  ui::tap(tile("T0"));
  app::settle(moonraker);
  CHECK(moonraker.gcodes().empty());

  ui::tap(tile("T2"));
  app::settle(moonraker);
  CHECK(is_blue(tile("T2")));
  CHECK_FALSE(is_blue(tile("T0")));
  REQUIRE(moonraker.gcodes().size() == 1);
  CHECK(moonraker.gcodes().back() == "_T_USE T=2");

  // A tool change on the printer shows.
  moonraker.push_status({{"zmod_color", {{"active_tool_id", 3}}}});
  CHECK(app::wait_until([&] { return is_blue(tile("T3")); }));
  CHECK_FALSE(is_blue(tile("T2")));
}

TEST_CASE("Remove extruder parks the selected C5 Pro tool") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  REQUIRE(ui::find_label("Remove") != nullptr);
  ui::tap(tile("T2"));
  ui::tap_label("Remove");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 2; }));
  CHECK(moonraker.gcodes()[0] == "_T_USE T=2");
  CHECK(moonraker.gcodes()[1] == "_T_OUT");

  moonraker.push_status({{"zmod_color", {{"active_tool_id", -1}}}});
  app::settle(moonraker);
  CHECK_FALSE(is_blue(tile("T2")));
  ui::tap_label("Remove");
  app::settle(moonraker);
  CHECK(moonraker.gcodes().size() == 2);
}

TEST_CASE("Remove extruder does nothing if the C5 Pro carriage is empty") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  moonraker.push_status({{"zmod_color", {{"active_tool_id", -1}}}});
  app::settle(moonraker);

  REQUIRE(ui::find_label("Remove") != nullptr);
  ui::tap_label("Remove");
  app::settle(moonraker);
  CHECK(moonraker.gcodes().empty());
}

TEST_CASE("Remove extruder is blocked while printing and allowed while paused on C5 Pro") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  for (const char *status : {"printing", "paused"}) {
    moonraker.push_status({{"print_stats", {{"filename", "cube.gcode"}, {"state", status}}}});
    app::settle(moonraker);
    ui::tap_tab(Nav::HOME);
    ui::tap_label("Extrude");
    app::settle(moonraker);

    ui::tap_label("Remove");
    app::settle(moonraker);
    if (std::string(status) == "printing") {
      CHECK(moonraker.gcodes().empty());
    } else {
      REQUIRE(moonraker.gcodes().size() == 1);
      CHECK(moonraker.gcodes().front() == "_T_OUT");
    }
  }
}

TEST_CASE("Load on a C5 Pro nozzle not in use changes the tool first") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  ui::tap(tile("T2"));
  ui::tap_label("Load");
  REQUIRE(app::wait_until([&] { return !moonraker.gcodes().empty(); }));
  std::string g = moonraker.gcodes().back();
  INFO(g);
  REQUIRE(moonraker.gcodes().size() == 2);
  CHECK(moonraker.gcodes().front() == "_T_USE T=2");
  CHECK(g.rfind("LOAD_FILAMENT T=2 ", 0) == 0);
}

// Unload: M109 and G1 E on the active tool.
TEST_CASE("Unload on a C5 Pro nozzle not in use changes the tool first") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  ui::tap(tile("T1"));
  ui::tap_label("Unload");
  REQUIRE(app::wait_until([&] { return !moonraker.gcodes().empty(); }));
  std::string g = moonraker.gcodes().back();
  INFO(g);
  REQUIRE(moonraker.gcodes().size() == 2);
  CHECK(moonraker.gcodes().front() == "_T_USE T=1");
  CHECK(g.rfind("M109 S", 0) == 0);
  CHECK(g.find(" T1\n") != std::string::npos);
}

TEST_CASE("Load on the C5 Pro nozzle in use doesn't change the tool") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  ui::tap_label("Load");
  REQUIRE(app::wait_until([&] { return !moonraker.gcodes().empty(); }));
  std::string g = moonraker.gcodes().back();
  INFO(g);
  CHECK(g.rfind("LOAD_FILAMENT T=0 ", 0) == 0);
}

TEST_CASE("a C5 Pro nozzle can't be picked during a print") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  moonraker.push_status({{"print_stats", {{"filename", "cube.gcode"}, {"state", "printing"}}}});
  app::settle(moonraker);
  ui::tap_tab(Nav::HOME);
  ui::tap_label("Extrude");
  app::settle(moonraker);

  for (const char *name : {"T0", "T1", "T2", "T3", "Remove"}) {
    auto *obj = tile(name);
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    CHECK(lv_obj_has_state(obj, LV_STATE_DISABLED));
    lv_event_send(obj, LV_EVENT_SHORT_CLICKED, nullptr);
  }
  ui::tap(tile("T2"));
  app::settle(moonraker);
  CHECK(is_blue(tile("T0")));
  CHECK_FALSE(is_blue(tile("T2")));
  CHECK(moonraker.gcodes().empty());
  for (const char *name : {"Load", "Unload", "Cool down", "ColdPull"}) {
    auto *obj = ui::label_container(name);
    REQUIRE(obj != nullptr);
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    CHECK(lv_obj_has_state(obj, LV_STATE_DISABLED));
  }

  moonraker.push_status({{"zmod_color", {{"active_tool_id", 3}}}});
  CHECK(app::wait_until([&] { return is_blue(tile("T3")); }));
  CHECK_FALSE(is_blue(tile("T0")));
  CHECK(moonraker.gcodes().empty());
}

TEST_CASE("the AD5X extruder screen shows its nozzle's tile and keeps the T0-T3 buttons") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));
  moonraker.push_status({{"extruder", {{"temperature", 187.0}, {"target", 210.0}}}});
  app::settle(moonraker);

  auto texts = ui::row_texts("T0");
  INFO("Extruder tile: " << ui::join(texts));
  CHECK(std::find(texts.begin(), texts.end(), "187") != texts.end());
  CHECK(std::find(texts.begin(), texts.end(), "210") != texts.end());
  CHECK(std::find(texts.begin(), texts.end(), "/") == texts.end());  // a tile, not the line
  CHECK(tools_buttons_visible());
  CHECK(ui::find_label("Remove") == nullptr);
}

TEST_CASE("AD5X restores channel buttons when IFS status arrives after startup") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  auto subscription = moonraker.result("printer.objects.subscribe");
  subscription["status"].erase("zmod_color");
  moonraker.set_result("printer.objects.subscribe", subscription);
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));
  CHECK(ui::find_label("COLOR") != nullptr);
  CHECK(ui::find_label("MACRO") == nullptr);
  CHECK_FALSE(tools_buttons_visible());

  moonraker.push_status({{"zmod_color", {{"total_tools", 1}, {"color_limit", 4},
                                       {"active_tool_id", 2}}}});
  app::settle(moonraker);
  CHECK(tools_buttons_visible());
  CHECK(ui::find_label("T2") != nullptr);
  ui::tap_label("Load");
  REQUIRE(app::wait_until([&] { return !moonraker.gcodes().empty(); }));
  CHECK(moonraker.gcodes().back().rfind("LOAD_FILAMENT T=0 ", 0) == 0);
}

TEST_CASE("AD5X filament actions use physical extruder T0 for every IFS channel") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));

  for (int channel = 0; channel < 4; ++channel) {
    CAPTURE(channel);
    moonraker.push_status({{"zmod_color", {{"active_tool_id", channel}}}});
    app::settle(moonraker);
    size_t count = moonraker.gcodes().size();

    ui::tap_label("Load");
    REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == count + 1; }));
    ++count;
    CHECK(moonraker.gcodes().back().rfind("LOAD_FILAMENT T=0 ", 0) == 0);

    ui::tap_label("Unload");
    REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == count + 1; }));
    ++count;
    CHECK(moonraker.gcodes().back().rfind("M109 S", 0) == 0);
    CHECK(moonraker.gcodes().back().find(" T0\n") != std::string::npos);

    ui::tap_label("ColdPull");
    REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == count + 1; }));
    ++count;
    CHECK(moonraker.gcodes().back() == "COLDPULL T=0");

    ui::tap_label("COLOR");
    REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == count + 1; }));
    CHECK(moonraker.gcodes().back().rfind("_GUPPY_MACRO T=" + std::to_string(channel) + " ", 0) == 0);
  }
}

TEST_CASE("AD5X nozzle label follows the confirmed channel while keeping the same heater") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));
  auto *nozzle = tile("T0");
  const int channels[] = {1, 2, 3, -1, 0};
  const char *names[] = {"T1", "T2", "T3", "T-", "T0"};
  for (int i = 0; i < 5; ++i) {
    moonraker.push_status({{"zmod_color", {{"active_tool_id", channels[i]}}},
                           {"extruder", {{"temperature", 187.0 + i}, {"target", 250.0}}}});
    app::settle(moonraker);
    CHECK(tile(names[i]) == nozzle);
    const auto values = ui::row_texts(names[i]);
    CHECK(std::find(values.begin(), values.end(), std::to_string(187 + i)) != values.end());
    CHECK(std::find(values.begin(), values.end(), "250") != values.end());
  }
}

TEST_CASE("AD5X channel stripes follow filament colors without changing button backgrounds") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));

  lv_obj_t *matrix = nullptr;
  for (auto *obj : ui::btnmatrices("T0")) {
    if (ui::is_shown(obj)) {
      matrix = obj;
      break;
    }
  }
  REQUIRE(matrix != nullptr);
  moonraker.push_status({{"zmod_color", {{"slots", json::array({
    {{"ID", "1"}, {"HEX", "FFFFFF"}, {"hasFilament", true}},
    {{"ID", 2}, {"HEX", "#000000"}, {"hasFilament", true}},
    {{"ID", "3"}, {"HEX", "FF0000"}, {"hasFilament", false}},
    {{"ID", "4"}, {"Color", "12AB34"}, {"hasFilament", true}}
  })}}}});
  app::settle(moonraker);
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    const uint32_t expected[] = {0xFFFFFF, 0x000000, 0x1000000, 0x12AB34};
    for (uint32_t i = 0; i < 4; ++i) {
      lv_draw_rect_dsc_t rect;
      lv_draw_rect_dsc_init(&rect);
      rect.border_width = 0;
      rect.bg_color = lv_color_hex(0xABCDEF);
      lv_obj_draw_part_dsc_t part{};
      part.part = LV_PART_ITEMS;
      part.id = i;
      part.rect_dsc = &rect;
      lv_event_send(matrix, LV_EVENT_DRAW_PART_BEGIN, &part);
      CHECK(lv_color_to32(rect.bg_color) == lv_color_to32(lv_color_hex(0xABCDEF)));
      if (expected[i] > 0xFFFFFF) {
        CHECK(rect.border_width == 0);
      } else {
        CHECK(rect.border_width == SensorContainer::stripe_width());
        CHECK(static_cast<int>(rect.border_side) == LV_BORDER_SIDE_BOTTOM);
        CHECK(lv_color_to32(rect.border_color) == lv_color_to32(lv_color_hex(expected[i])));
      }
    }
  }
  moonraker.push_status({{"zmod_color", {{"slots", json::array()}}}});
  app::settle(moonraker);
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  lv_draw_rect_dsc_t rect;
  lv_draw_rect_dsc_init(&rect);
  rect.border_width = 0;
  lv_obj_draw_part_dsc_t part{};
  part.part = LV_PART_ITEMS;
  part.id = 0;
  part.rect_dsc = &rect;
  lv_event_send(matrix, LV_EVENT_DRAW_PART_BEGIN, &part);
  CHECK(rect.border_width == 0);
}

TEST_CASE("AD5X channel buttons match the nozzle tile and stay above the actions") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));

  auto *matrix = static_cast<lv_obj_t *>(nullptr);
  for (auto *obj : ui::btnmatrices("T0")) {
    if (ui::is_shown(obj)) {
      matrix = obj;
      break;
    }
  }
  REQUIRE(matrix != nullptr);
  const auto nozzle = ui::coords(tile("T0"));
  const auto channels = ui::coords(matrix);
  const auto width = lv_area_get_width(&nozzle);
  const auto gap = SensorContainer::tile_gap();
  CHECK(channels.x1 == nozzle.x2 + 1 + gap);
  CHECK(channels.y1 == nozzle.y1);
  CHECK(channels.y2 == nozzle.y2);
  CHECK(lv_area_get_width(&channels) == 4 * width + 3 * gap);
  CHECK(channels.x2 < 800);

  for (const char *name : {"Load", "Unload", "COLOR", "Cool down", "Spoolman", "ColdPull"}) {
    auto *obj = ui::label_container(name);
    REQUIRE(obj != nullptr);
    CHECK(ui::coords(obj).y1 > channels.y2);
  }

  // Каналы не меняются от нажатий и не отправляют команды.
  for (int channel = 0; channel < 4; ++channel) {
    ui::tap_at(channels.x1 + channel * (width + gap) + width / 2,
               (channels.y1 + channels.y2) / 2);
    app::settle(moonraker);
    CHECK(moonraker.gcodes().empty());
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    CHECK_FALSE(lv_obj_has_flag(matrix, LV_OBJ_FLAG_CLICKABLE));
    for (int i = 0; i < 4; ++i) {
      CHECK(lv_btnmatrix_has_btn_ctrl(matrix, i, LV_BTNMATRIX_CTRL_CHECKED) == (i == 0));
      CHECK_FALSE(lv_btnmatrix_has_btn_ctrl(matrix, i, LV_BTNMATRIX_CTRL_DISABLED));
    }
  }

  // Подсветка меняется только по подтверждённому статусу принтера.
  for (int active : {2, -1, 3}) {
    moonraker.push_status({{"zmod_color", {{"active_tool_id", active}}}});
    app::settle(moonraker);
    ui::tap_at(channels.x1 + width / 2, (channels.y1 + channels.y2) / 2);
    app::settle(moonraker);
    CHECK(moonraker.gcodes().empty());
    {
      std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
      for (int i = 0; i < 4; ++i)
        CHECK(lv_btnmatrix_has_btn_ctrl(matrix, i, LV_BTNMATRIX_CTRL_CHECKED) == (i == active));
    }
    if (active == -1) {
      ui::tap_label("Load");
      app::settle(moonraker);
      CHECK(moonraker.gcodes().empty());
    }
  }

  ui::tap_label("COLOR");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 1; }));
  CHECK(moonraker.gcodes().back().rfind("_GUPPY_MACRO T=3 ", 0) == 0);
}

TEST_CASE("the AD5M nozzle tile on the extruder screen is not selectable") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open_extruder_screen(moonraker);

  auto texts = ui::row_texts("T0");
  CHECK(std::find(texts.begin(), texts.end(), "/") == texts.end());
  CHECK_FALSE(is_blue(tile("T0")));
  CHECK(has_stripe(tile("T0")));
  CHECK(ui::find_label("Remove") == nullptr);
  CHECK(ui::find_label("MACRO") != nullptr);
  CHECK(ui::find_label("COLOR") == nullptr);
  ui::tap(tile("T0"));
  app::settle(moonraker);
  CHECK_FALSE(is_blue(tile("T0")));
  CHECK(moonraker.gcodes().empty());
}

TEST_CASE("a printer without zmod_color uses MACRO and sends the same macro") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  open_extruder_screen(moonraker);
  REQUIRE(ui::find_label("MACRO") != nullptr);
  ui::tap_label("MACRO");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 1; }));
  CHECK(moonraker.gcodes().back().rfind("_GUPPY_MACRO T=0 ", 0) == 0);
}

TEST_CASE("the extruder screen's nozzle tile sits where Home's extruder tile does") {
  FakeMoonraker moonraker(app::fixture("ad5m_basic.json"));
  app::start(moonraker);
  app::wait_ready(moonraker);
  auto home = tile_and_icon("T0");
  ui::tap_label("Extrude");
  moonraker.push_status({{"extruder", {{"temperature", 30.0}}}});
  app::settle(moonraker);
  auto ext = tile_and_icon("T0");

  INFO("home tile " << home.first.x1 << "," << home.first.y1 << " icon " << home.second.x1 << "," << home.second.y1
       << "; extrude tile " << ext.first.x1 << "," << ext.first.y1 << " icon " << ext.second.x1 << "," << ext.second.y1);
  CHECK(ext.first.x1 == home.first.x1);
  CHECK(ext.first.y1 == home.first.y1);
  CHECK(ext.second.x1 == home.second.x1);
  CHECK(ext.second.y1 == home.second.y1);
}

// Rectangular, as on the PID screen: the corners of Home's tiles, not of
// the temperature buttons.
TEST_CASE("the selected nozzle's background has the corners of Home's tiles") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  app::start(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  app::wait_ready(moonraker);
  lv_obj_t *home_bed = tile("Bed");
  lv_coord_t want;
  {
    std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
    want = lv_obj_get_style_radius(home_bed, 0);
  }
  ui::tap_label("Extrude");
  moonraker.push_status({{"extruder", {{"temperature", 30.0}}}});
  app::settle(moonraker);
  auto temps = ui::btnmatrices("200");
  REQUIRE(!temps.empty());
  lv_obj_t *t0 = tile("T0");
  REQUIRE(is_blue(t0));
  std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
  INFO("tile radius " << lv_obj_get_style_radius(t0, 0) << ", Home's " << want
       << ", buttons' " << lv_obj_get_style_radius(temps.front(), LV_PART_ITEMS));
  CHECK(lv_obj_get_style_radius(t0, 0) == want);
}

// A tile's tool is the number in its extruder's name, not its place in the row.
TEST_CASE("a C5 Pro nozzle left out of the config keeps the other tiles' tools") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro", "extruder1"));

  ui::tap(tile("T2"));
  ui::tap_label("Load");
  REQUIRE(app::wait_until([&] { return !moonraker.gcodes().empty(); }));
  REQUIRE(moonraker.gcodes().size() == 2);
  CHECK(moonraker.gcodes().front() == "_T_USE T=2");
  CHECK(moonraker.gcodes().back().rfind("LOAD_FILAMENT T=2 ", 0) == 0);

  moonraker.push_status({{"zmod_color", {{"active_tool_id", 3}}}});
  CHECK(app::wait_until([&] { return is_blue(tile("T3")); }));
  CHECK_FALSE(is_blue(tile("T2")));
}

// No tool in the head: nothing selected and Load off until a nozzle is picked.
TEST_CASE("a C5 Pro nozzle picked with no tool in the head enables Load") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  moonraker.push_status({{"zmod_color", {{"active_tool_id", -1}}}});
  app::settle(moonraker);
  CHECK_FALSE(is_blue(tile("T0")));

  ui::tap_label("Load");
  app::settle(moonraker);
  CHECK(moonraker.gcodes().empty());

  ui::tap(tile("T1"));
  app::settle(moonraker);
  REQUIRE(moonraker.gcodes().size() == 1);
  CHECK(moonraker.gcodes().front() == "_T_USE T=1");
  ui::tap_label("Load");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 2; }));
  CHECK(moonraker.gcodes().back().rfind("LOAD_FILAMENT T=1 ", 0) == 0);
}

// One nozzle: a tap picks nothing, the buttons follow the printer's tool.
TEST_CASE("a tap on the AD5X nozzle with no channel active keeps Load off") {
  FakeMoonraker moonraker(app::fixture("ad5x_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_ad5x.json", "AD5X"));
  moonraker.push_status({{"zmod_color", {{"active_tool_id", -1}}}});
  app::settle(moonraker);

  ui::tap(tile("T-"));
  ui::tap_label("Load");
  app::settle(moonraker);
  CHECK(moonraker.gcodes().empty());
}

// COLOR доступен без активного сопла и не вызывает переключение инструмента.
TEST_CASE("COLOR works without an active C5 Pro tool") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));
  moonraker.push_status({{"zmod_color", {{"active_tool_id", -1}}}});
  app::settle(moonraker);

  ui::tap_label("COLOR");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 1; }));
  CHECK(moonraker.gcodes().front().rfind("_GUPPY_MACRO T=-1 ", 0) == 0);

  ui::tap(tile("T3"));
  app::settle(moonraker);
  REQUIRE(moonraker.gcodes().size() == 2);
  CHECK(moonraker.gcodes().back() == "_T_USE T=3");

  ui::tap_label("COLOR");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 3; }));
  CHECK(moonraker.gcodes().back().rfind("_GUPPY_MACRO T=3 ", 0) == 0);
}

TEST_CASE("ColdPull does not switch a C5 Pro tool again") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  ui::tap(tile("T2"));
  app::settle(moonraker);
  REQUIRE(moonraker.gcodes().size() == 1);
  CHECK(moonraker.gcodes().front() == "_T_USE T=2");

  ui::tap_label("ColdPull");
  REQUIRE(app::wait_until([&] { return moonraker.gcodes().size() == 2; }));
  CHECK(moonraker.gcodes().back() == "COLDPULL T=2");
}

TEST_CASE("extruder actions form symmetric columns aligned with settings") {
  FakeMoonraker moonraker(app::fixture("c5pro_basic.json"));
  open_extruder_screen(moonraker, app::zmod_sensors("guppyconfig_c5pro.json", "C5Pro"));

  const auto top = ui::coords(tile("Remove"));
  const char *settings[] = {"Extruder temperature", "Extrusion length", "Extrusion speed (mm/s)"};
  const char *left[] = {"Load", "Unload", "Spoolman"};
  const char *right[] = {"COLOR", "Cool down", "ColdPull"};
  lv_coord_t previous_bottom = top.y2;
  for (int row = 0; row < 3; ++row) {
    auto *label = ui::find_label(settings[row]);
    auto *a = ui::label_container(left[row]);
    auto *b = ui::label_container(right[row]);
    REQUIRE(label != nullptr);
    REQUIRE(a != nullptr);
    REQUIRE(b != nullptr);
    lv_obj_t *selector;
    {
      std::lock_guard<std::mutex> lock(GuppyScreen::get()->get_lock());
      selector = lv_obj_get_parent(label);
    }
    const auto s = ui::coords(selector);
    const auto l = ui::coords(a);
    const auto r = ui::coords(b);
    CHECK(l.x2 < s.x1);
    CHECK(s.x2 < r.x1);
    CHECK(std::abs(lv_area_get_width(&l) - lv_area_get_width(&r)) <= 1);
    CHECK(s.y1 > previous_bottom);
    CHECK(l.y1 > previous_bottom);
    CHECK(r.y1 > previous_bottom);
    CHECK(std::abs((s.y1 + s.y2) - (l.y1 + l.y2)) <= 2);
    CHECK(std::abs((l.y1 + l.y2) - (r.y1 + r.y2)) <= 2);
    previous_bottom = std::max({s.y2, l.y2, r.y2});
  }
}
