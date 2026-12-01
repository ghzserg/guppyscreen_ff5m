#include "extruder_panel.h"
#include "nav.h"
#include "state.h"
#include "config.h"
#include "spdlog/spdlog.h"

#include <algorithm>
#include <limits>
#include <cstdlib>

LV_IMG_DECLARE(spoolman_img);
LV_IMG_DECLARE(coldpull);
LV_IMG_DECLARE(extrude_img);
LV_IMG_DECLARE(retract_img);
LV_IMG_DECLARE(color_img);
LV_IMG_DECLARE(extruder);
LV_IMG_DECLARE(cooldown_img);
LV_FONT_DECLARE(notosemi_20);

ExtruderPanel::ExtruderPanel(KWebSocketClient &websocket_client,
                             std::mutex &lock,
                             Numpad &numpad
                             ,SpoolmanPanel &sm
)
  : NotifyConsumer(lock)
  , ws(websocket_client)
  , panel_cont(lv_obj_create(Nav::get().content()))
  , spoolman_panel(sm)
  , extruder_temp(ws, panel_cont, &extruder, 150,
#ifdef GUPPY_FF5M
          "T0",
#else
          _("Extruder") /* "Экструдер" */,
#endif
          lv_palette_main(LV_PALETTE_RED), false, true, numpad, "extruder", NULL, NULL)
  , temp_selector(panel_cont, _("Extruder temperature") /* "Температура экструдера (C)" */,
                  {"200", "220", "240", "250", "260", "280", "300", "320", ""}, 3, &ExtruderPanel::_handle_callback, this)
  , length_selector(panel_cont, _("Extrusion length") /* "Длина экструзии (мм)" */,
                  {"10", "20", "50", "100", "120", "200", "300", ""}, 3, &ExtruderPanel::_handle_callback, this)
  , speed_selector(panel_cont, _("Extrusion speed (mm/s)") /* "Скорость экструзии (мм/с)" */,
                  {"1", "2", "5", "10", "25", "35", "50", ""}, 2, &ExtruderPanel::_handle_callback, this)
  , tools_btnmatrix(NULL)
  , active_tool_id(0)
  , total_tools(1)
  , load_btn(panel_cont, &extrude_img, _("Load") /* "Загрузить" */, &ExtruderPanel::_handle_callback, this)
  , retract_btn(panel_cont, &retract_img, _("Unload") /* "Выгрузить" */, &ExtruderPanel::_handle_callback, this)
  , code_btn(panel_cont, &color_img, "COLOR" /* "COLOR" */, &ExtruderPanel::_handle_callback, this)
  , spoolman_btn(panel_cont, &spoolman_img, "Spoolman", &ExtruderPanel::_handle_callback, this)
  , cooldown_btn(panel_cont, &cooldown_img, _("Cool down") /* "Остудить" */, &ExtruderPanel::_handle_callback, this)
  , coldpull_btn(panel_cont, &coldpull, "ColdPull", &ExtruderPanel::_handle_callback, this)
  , load_filament_macro("LOAD_FILAMENT")
  , code_macro("_GUPPY_MACRO")
  , cooldown_macro("TURN_OFF_HEATERS")
#ifdef GUPPY_FF5M
  , nozzle_tiles(ws, panel_cont, numpad)
#endif
{
  Config *conf = Config::get_instance();
  auto df = conf->get_json("/default_printer");
  if (!df.empty()) {
    auto v = conf->get_json(conf->df() + "default_macros/load_filament");
    if (!v.is_null()) {
      load_filament_macro = v.template get<std::string>();
    }

    v = conf->get_json(conf->df() + "default_macros/code");
    if (!v.is_null()) {
      code_macro = v.template get<std::string>();
    }

    v = conf->get_json(conf->df() + "default_macros/cooldown");
    if (!v.is_null()) {
      cooldown_macro = v.template get<std::string>();
    }
  }

  lv_obj_move_background(panel_cont);
  lv_obj_clear_flag(panel_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(panel_cont, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_all(panel_cont, 0, 0);

  static const char * btnm_map[] = {"T0", "T1", "T2", "T3", ""};
  tools_btnmatrix = lv_btnmatrix_create(panel_cont);
  lv_btnmatrix_set_map(tools_btnmatrix, btnm_map);
  lv_btnmatrix_set_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_CHECKABLE);
  lv_btnmatrix_set_one_checked(tools_btnmatrix, true);
  lv_btnmatrix_set_btn_ctrl(tools_btnmatrix, active_tool_id, LV_BTNMATRIX_CTRL_CHECKED);
  lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_event_cb(tools_btnmatrix, &ExtruderPanel::_handle_callback, LV_EVENT_VALUE_CHANGED, this);

  // Переводим кнопки в плавающий режим и жестко выравниваем по правому верхнему углу
  lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_FLOATING);
  lv_obj_align(tools_btnmatrix, LV_ALIGN_TOP_RIGHT, -110, 10); // Сдвиг на 110px влево (безопасная зона)
  lv_obj_set_size(tools_btnmatrix, 180, 35);                  // Компактный размер для аккуратного ряда

  // Устанавливаем зазоры между кнопками матрицы, чтобы T0 T1 T2 T3 не слипались
  lv_obj_set_style_pad_column(tools_btnmatrix, 10, 0); // Зазор 10px между кнопками
  lv_obj_set_style_pad_all(tools_btnmatrix, 2, 0);

#ifndef GUPPY_FF5M
  spoolman_btn.disable();
#else
  lv_obj_add_flag(nozzle_tiles.get_container(), LV_OBJ_FLAG_FLOATING);
  lv_obj_add_event_cb(tools_btnmatrix, [](lv_event_t *e) {
    auto *self = static_cast<ExtruderPanel *>(lv_event_get_user_data(e));
    auto *dsc = lv_event_get_draw_part_dsc(e);
    if (dsc->part != LV_PART_ITEMS || dsc->id >= 4 || !dsc->rect_dsc) return;
    const uint32_t color = self->channel_colors[dsc->id];
    if (color > 0xFFFFFF) return;
    dsc->rect_dsc->border_color = lv_color_hex(color);
    dsc->rect_dsc->border_side = LV_BORDER_SIDE_BOTTOM;
    dsc->rect_dsc->border_width = SensorContainer::stripe_width();
    dsc->rect_dsc->border_opa = LV_OPA_COVER;
  }, LV_EVENT_DRAW_PART_BEGIN, this);
#endif

  static lv_coord_t grid_main_row_dsc[] = {
    static_cast<lv_coord_t>(90 * lv_disp_get_physical_ver_res(NULL) / 480), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
    LV_GRID_TEMPLATE_LAST};
  static lv_coord_t grid_main_col_dsc[] = {LV_GRID_FR(2), LV_GRID_FR(7), LV_GRID_FR(2), LV_GRID_TEMPLATE_LAST};

  lv_obj_clear_flag(panel_cont, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_set_grid_dsc_array(panel_cont, grid_main_col_dsc, grid_main_row_dsc);
  lv_obj_add_flag(extruder_temp.get_sensor(), LV_OBJ_FLAG_FLOATING);
  lv_obj_align(extruder_temp.get_sensor(), LV_ALIGN_TOP_LEFT, 50, 0);

  // Верхний ряд оставлен для плиток сопел; остальные ряды общие для настроек и действий.
  lv_obj_set_grid_cell(load_btn.get_container(),     LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_CENTER, 1, 1);
  lv_obj_set_grid_cell(retract_btn.get_container(),  LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_CENTER, 2, 1);
  lv_obj_set_grid_cell(spoolman_btn.get_container(), LV_GRID_ALIGN_STRETCH, 0, 1, LV_GRID_ALIGN_CENTER, 3, 1);

  lv_obj_set_grid_cell(temp_selector.get_container(),   LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_CENTER, 1, 1);
  lv_obj_set_grid_cell(length_selector.get_container(), LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_CENTER, 2, 1);
  lv_obj_set_grid_cell(speed_selector.get_container(),  LV_GRID_ALIGN_STRETCH, 1, 1, LV_GRID_ALIGN_CENTER, 3, 1);

  lv_obj_set_grid_cell(code_btn.get_container(),     LV_GRID_ALIGN_STRETCH, 2, 1, LV_GRID_ALIGN_CENTER, 1, 1);
  lv_obj_set_grid_cell(cooldown_btn.get_container(), LV_GRID_ALIGN_STRETCH, 2, 1, LV_GRID_ALIGN_CENTER, 2, 1);
  lv_obj_set_grid_cell(coldpull_btn.get_container(), LV_GRID_ALIGN_STRETCH, 2, 1, LV_GRID_ALIGN_CENTER, 3, 1);

  ws.register_notify_update(this);
}

ExtruderPanel::~ExtruderPanel() {
  if (panel_cont != NULL) {
    lv_obj_del(panel_cont);
    panel_cont = NULL;
  }
}

void ExtruderPanel::set_print_locked(bool printing) {
  ButtonContainer::set_print_locked(printing, {&load_btn, &retract_btn, &cooldown_btn, &coldpull_btn});
  if (printing && lv_obj_has_flag(tools_btnmatrix, LV_OBJ_FLAG_CLICKABLE))
    lv_btnmatrix_set_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_DISABLED);
  else lv_btnmatrix_clear_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_DISABLED);
#ifdef GUPPY_FF5M
  nozzle_tiles.set_disabled(printing);
#endif
  enable_actions(active_tool_id >= 0 && active_tool_id < total_tools);
}

void ExtruderPanel::foreground() {
  lv_obj_move_foreground(panel_cont);
}

void ExtruderPanel::enable_spoolman() {
  spoolman_btn.enable();
}

void ExtruderPanel::consume(json& j) {
  std::lock_guard<std::mutex> lock(lv_lock);

  const bool initial = j.contains("/result/status"_json_pointer);
  const json &status = initial ? j.at("/result/status"_json_pointer) : j["/params/0"_json_pointer];
  const auto total = status.find("zmod_color");
  if (initial) {
#ifdef GUPPY_FF5M
    const auto objects = State::get_instance()->get_data_copy("/printer_objs/objects"_json_pointer);
    code_btn.set_text(std::find(objects.begin(), objects.end(), "zmod_color") != objects.end()
                      ? "COLOR" : "MACRO");
#endif
    total_tools = 1;
    active_tool_id = 0;
    last_rendered_tool_id = last_rendered_target = last_rendered_value = -99;
  }

  if (initial || (total != status.end() && total->is_object())) {
    bool tools_changed = initial;
    bool active_changed = initial;
    if (total != status.end() && total->is_object()) {
      auto count = total->find("total_tools");
#ifdef GUPPY_FF5M
      // AD5X: total_tools — число сопел, color_limit — число каналов IFS.
      auto channels = total->find("color_limit");
      if (!nozzle_tiles.selectable() && channels != total->end() && channels->is_number_integer()) {
        total_tools = std::clamp(channels->get<int>(), 1, 4);
        tools_changed = true;
      } else if (count != total->end() && count->is_number_integer()) {
        auto limit = State::get_instance()->get_data_copy("/printer_state/zmod_color/color_limit"_json_pointer);
        total_tools = !nozzle_tiles.selectable() && limit.is_number_integer()
            ? std::clamp(limit.get<int>(), 1, 4) : count->get<int>();
        tools_changed = true;
      }
#else
      if (count != total->end() && count->is_number_integer()) {
        total_tools = count->get<int>();
        tools_changed = true;
      }
#endif
      auto active = total->find("active_tool_id");
      if (active != total->end() && active->is_number_integer()) {
        active_tool_id = active->get<int>();
        active_changed = true;
      }
    }

    if (tools_changed) {
      bool tiles = false;
#ifdef GUPPY_FF5M
      tiles = nozzle_tiles.selectable();
#endif
      if (total_tools > 1 && !tiles) {
#ifdef GUPPY_FF5M
        // Каналы IFS — индикаторы, загрузка и выгрузка выполняются через COLOR.
        if (State::get_instance()->get_data_copy("/printer_state/zmod_color/total_tools"_json_pointer) == 1) {
          lv_obj_clear_flag(tools_btnmatrix, LV_OBJ_FLAG_CLICKABLE);
          lv_btnmatrix_clear_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_DISABLED);
        } else {
          lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_CLICKABLE);
          if (State::print_active())
            lv_btnmatrix_set_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_DISABLED);
        }
#endif
        lv_obj_clear_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN);
      } else {
        lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN);
      }
    }
    if (active_changed || tools_changed) {
      const bool valid = active_tool_id >= 0 && active_tool_id < total_tools;
      const int confirmed = valid ? active_tool_id : -99;
#ifdef GUPPY_FF5M
      nozzle_tiles.show_selected(active_tool_id);
#endif
      if (confirmed != last_rendered_tool_id) {
        last_rendered_target = last_rendered_value = -99;
        last_rendered_tool_id = confirmed;
      }
      if (valid && active_tool_id < 4)
        lv_btnmatrix_set_btn_ctrl(tools_btnmatrix, active_tool_id, LV_BTNMATRIX_CTRL_CHECKED);
      else
        lv_btnmatrix_clear_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_CHECKED);
      enable_actions(valid);
    }
  }

#ifdef GUPPY_FF5M
  if (remove_tool_tile && status.contains("/print_stats/state"_json_pointer))
    enable_actions(active_tool_id >= 0 && active_tool_id < total_tools);
  if (!nozzle_tiles.empty()) {
    // У AD5X одно сопло: подпись показывает подтверждённый принтером канал.
    if (total_tools > 1 && !nozzle_tiles.selectable()) {
      if (status.contains("/zmod_color/slots"_json_pointer))
        update_channel_colors(status.at("/zmod_color/slots"_json_pointer));
      else if (initial)
        update_channel_colors(json::array());
      if (auto *tile = nozzle_tiles.tile(0)) {
        const int tool = last_rendered_tool_id;
        tile->set_name(tool >= 0 && tool < total_tools && tool < 4
                           ? lv_btnmatrix_get_btn_text(tools_btnmatrix, tool) : "T-");
      }
    }
    nozzle_tiles.update(j, true);
    return;  // the extruder line below is hidden
  }
#endif

  int effective_id = (active_tool_id >= 0) ? active_tool_id : 0;
  std::string ext_name = "extruder" + (effective_id > 0 ? std::to_string(effective_id) : "");

  const auto heater = status.find(ext_name);
  auto target_value = heater != status.end() && heater->is_object() ? heater->value("target", json()) : json();
  if (target_value.is_null() && last_rendered_target == -99) {
    target_value = State::get_instance()->get_data(json::json_pointer("/printer_state/" + ext_name + "/target"));
  }

  if (!target_value.is_null()) {
    int target = target_value.template get<int>();
    if (target != last_rendered_target) {
        extruder_temp.update_target(target);
        last_rendered_target = target;
    }
  }

  auto temp_value = heater != status.end() && heater->is_object() ? heater->value("temperature", json()) : json();
  if (temp_value.is_null() && last_rendered_value == -99) {
    temp_value = State::get_instance()->get_data(json::json_pointer("/printer_state/" + ext_name + "/temperature"));
  }

  if (!temp_value.is_null()) {
    int value = temp_value.template get<int>();
    if (value != last_rendered_value) {
        extruder_temp.update_value(value);
        last_rendered_value = value;
    }
  }
}

void ExtruderPanel::handle_callback(lv_event_t *e) {
  spdlog::trace("handling extruder panel callback");
  if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
    lv_obj_t *selector = lv_event_get_target(e);
    uint32_t idx = lv_btnmatrix_get_selected_btn(selector);
    const char * v = lv_btnmatrix_get_btn_text(selector, idx);

    if (selector == tools_btnmatrix) {
      if (!lv_obj_has_flag(tools_btnmatrix, LV_OBJ_FLAG_CLICKABLE)) {
        lv_btnmatrix_clear_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_CHECKED);
        if (active_tool_id >= 0 && active_tool_id < total_tools && active_tool_id < 4)
          lv_btnmatrix_set_btn_ctrl(tools_btnmatrix, active_tool_id, LV_BTNMATRIX_CTRL_CHECKED);
        return;
      }
      if (State::print_active()) return;
      active_tool_id = idx;
      ws.gcode_script(fmt::format("_T_USE T={}", active_tool_id));
      return;
    }

    if (selector == temp_selector.get_selector()) {
      temp_selector.set_selected_idx(idx);
    }

    if (selector == length_selector.get_selector()) {
      length_selector.set_selected_idx(idx);
    }

    if (selector == speed_selector.get_selector()) {
      speed_selector.set_selected_idx(idx);
    }

    spdlog::trace("selector {} {} {}, {} {} {}", fmt::ptr(selector), idx, v,
                  fmt::ptr(temp_selector.get_selector()),
                  fmt::ptr(length_selector.get_selector()),
                  fmt::ptr(speed_selector.get_selector()));
  } else if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) {
    lv_obj_t *btn = lv_event_get_current_target(e);
    if ((btn == load_btn.get_container() || btn == retract_btn.get_container() ||
         btn == cooldown_btn.get_container() || btn == coldpull_btn.get_container()) &&
        State::print_active()) return;

    int extruder_id = active_tool_id;
#ifdef GUPPY_FF5M
    // У AD5X каналы IFS используют один физический экструдер T0.
    if (total_tools > 1 && State::get_instance()->get_data_copy("/printer_state/zmod_color/total_tools"_json_pointer) == 1)
      extruder_id = 0;
#endif

    if (btn == coldpull_btn.get_container()) {
      coldpull_btn.disable();
      ws.gcode_script(fmt::format("COLDPULL T={}", extruder_id));
      coldpull_btn.enable();
    }

    if (btn == retract_btn.get_container()) {
      retract_btn.disable();
      const char * temp = lv_btnmatrix_get_btn_text(temp_selector.get_selector(),
                                                   temp_selector.get_selected_idx());
      const char * len = lv_btnmatrix_get_btn_text(length_selector.get_selector(),
                                                   length_selector.get_selected_idx());
      const char *speed = lv_btnmatrix_get_btn_text(speed_selector.get_selector(),
                                                    speed_selector.get_selected_idx());
      ws.gcode_script(fmt::format("M109 S{} T{}\nM83\nG1 E-{} F{}", temp, extruder_id, len, std::stoi(speed) * 60));
      retract_btn.enable();
    }

    if (btn == code_btn.get_container()) {
      code_btn.disable();
      const char *temp = lv_btnmatrix_get_btn_text(temp_selector.get_selector(),
                                                     temp_selector.get_selected_idx());
      const char *len = lv_btnmatrix_get_btn_text(length_selector.get_selector(),
                                                    length_selector.get_selected_idx());
      const char *speed = lv_btnmatrix_get_btn_text(speed_selector.get_selector(),
                                                    speed_selector.get_selected_idx());
      ws.gcode_script(fmt::format("{} T={} EXTRUDER_TEMP={} EXTRUDE_LEN={} SPEED={}", code_macro, active_tool_id, temp, len, std::stoi(speed) * 60));
      code_btn.enable();
    }

    if (btn == load_btn.get_container()) {
      load_btn.disable();
      const char *temp = lv_btnmatrix_get_btn_text(temp_selector.get_selector(),
                                                   temp_selector.get_selected_idx());
      const char *len = lv_btnmatrix_get_btn_text(length_selector.get_selector(),
                                                  length_selector.get_selected_idx());
      const char *speed = lv_btnmatrix_get_btn_text(speed_selector.get_selector(),
                                                    speed_selector.get_selected_idx());
      ws.gcode_script(fmt::format("{} T={} EXTRUDER_TEMP={} EXTRUDE_LEN={} SPEED={}", load_filament_macro, extruder_id, temp, len, std::stoi(speed) * 60));
      load_btn.enable();
    }

#ifdef GUPPY_FF5M
    if (btn == remove_tool_tile && nozzle_tiles.selectable() &&
        active_tool_id >= 0 && active_tool_id < total_tools && nozzle_tiles.has_selection()) {
      if (!State::print_active()) ws.gcode_script("_T_OUT");
    }
#endif

    if (btn == cooldown_btn.get_container()) {
      cooldown_btn.disable();
      ws.gcode_script(cooldown_macro);
      cooldown_btn.enable();
    }

    if (btn == spoolman_btn.get_container()) {
      spoolman_btn.disable();
      spoolman_panel.foreground();
      spoolman_btn.enable();
    }
  }
}

void ExtruderPanel::enable_actions(bool tool_in_head) {
  bool on = tool_in_head;
#ifdef GUPPY_FF5M
  if (nozzle_tiles.selectable()) on = nozzle_tiles.has_selection();
#endif
  code_btn.enable();
  for (ButtonContainer *b : {&load_btn, &retract_btn, &coldpull_btn}) {
    if (on) b->enable(); else b->disable();
  }
#ifdef GUPPY_FF5M
  if (remove_tool_tile) {
    if (tool_in_head && nozzle_tiles.has_selection() && !State::print_active())
      lv_obj_clear_state(remove_tool_tile, LV_STATE_DISABLED);
    else
      lv_obj_add_state(remove_tool_tile, LV_STATE_DISABLED);
  }
#endif
}

#ifdef GUPPY_FF5M

void ExtruderPanel::update_channel_colors(const json &slots) {
  if (!slots.is_array()) return;
  uint32_t colors[4] = {0x1000000, 0x1000000, 0x1000000, 0x1000000};
  for (const auto &slot : slots) {
    if (!slot.is_object()) continue;
    auto id = slot.find("ID");
    if (id == slot.end()) continue;
    int number = 0;
    if (id->is_number_integer()) number = id->get<int>();
    else if (id->is_string()) {
      const auto &s = id->get_ref<const std::string &>();
      if (s.size() == 1 && s[0] >= '1' && s[0] <= '4') number = s[0] - '0';
    }
    if (number < 1 || number > 4) continue;
    auto present = slot.find("hasFilament");
    if (present != slot.end() && present->is_boolean() && !present->get<bool>()) continue;
    auto value = slot.find("HEX");
    if (value == slot.end()) value = slot.find("Color");
    if (value == slot.end() || !value->is_string()) continue;
    const auto &hex = value->get_ref<const std::string &>();
    const size_t start = hex.size() == 7 && hex[0] == '#' ? 1 : 0;
    if (hex.size() - start == 6 && hex.find_first_not_of("0123456789abcdefABCDEF", start) == std::string::npos)
      colors[number - 1] = std::strtoul(hex.c_str() + start, nullptr, 16);
  }
  bool changed = false;
  for (int i = 0; i < 4; ++i) {
    if (channel_colors[i] == colors[i]) continue;
    channel_colors[i] = colors[i];
    changed = true;
  }
  if (changed) lv_obj_invalidate(tools_btnmatrix);
}

void ExtruderPanel::update_filament_color(int tool, lv_color_t color, lv_opa_t opacity, bool enabled) {
  if (!nozzle_tiles.selectable()) return;
  auto *tile = nozzle_tiles.tile(tool);
  if (!tile) return;
  const lv_color_t &configured = nozzle_tiles.nozzle(tool)->color;
  auto *obj = tile->get_sensor();
  if (lv_color_to32(lv_obj_get_style_border_color(obj, LV_PART_MAIN)) != lv_color_to32(color))
    lv_obj_set_style_border_color(obj, color, LV_PART_MAIN);
  if (lv_obj_get_style_border_opa(obj, LV_PART_MAIN) != opacity)
    lv_obj_set_style_border_opa(obj, opacity, LV_PART_MAIN);
  tile->set_name_colored(!enabled, &configured);
}

void ExtruderPanel::create_nozzle_tiles(const std::vector<NozzleTiles::Nozzle> &nozzles, lv_coord_t left, lv_coord_t top) {
  lv_obj_align(nozzle_tiles.get_container(), LV_ALIGN_TOP_LEFT, left, top);  // where Home's are
  // При выборе сопла сразу переключаем инструмент; во время печати выбор запрещён.
  if (remove_tool_tile) {
    lv_obj_del(remove_tool_tile);
    remove_tool_tile = nullptr;
  }
  nozzle_tiles.create(nozzles, extruder_temp, true, active_tool_id, [this](int tool) {
    if (!nozzle_tiles.selectable()) return false;
    if (State::print_active()) return false;
    if (tool != active_tool_id) {
      active_tool_id = tool;
      ws.gcode_script(fmt::format("_T_USE T={}", tool));
    }
    nozzle_tiles.show_selected(tool);
    enable_actions(active_tool_id >= 0 && active_tool_id < total_tools);  // one nozzle: the printer's tool
    return true;
  });
  if (nozzles.size() == 1) {
    // Каналы AD5X рядом с плиткой сопла, с теми же размерами и зазорами.
    const lv_coord_t width = SensorContainer::tile_width();
    const lv_coord_t gap = SensorContainer::tile_gap();
    lv_obj_set_style_pad_all(tools_btnmatrix, 0, 0);
    lv_obj_set_style_pad_column(tools_btnmatrix, gap, 0);
    lv_obj_set_style_border_width(tools_btnmatrix, 0, 0);
    lv_obj_set_style_bg_opa(tools_btnmatrix, LV_OPA_TRANSP, 0);
    lv_obj_set_size(tools_btnmatrix, 4 * width + 3 * gap,
                    78 * ((double)lv_disp_get_physical_hor_res(NULL) / 800.0));
    lv_obj_align(tools_btnmatrix, LV_ALIGN_TOP_LEFT, left + width + gap, top);
  }
  if (nozzle_tiles.selectable()) {
    if (!Config::get_instance()->get<bool>("/use_filament_colors")) {
      for (const auto &nozzle : nozzles)
        nozzle_tiles.tile(nozzle.tool)->set_name_colored(true, &nozzle.color);
    }
    lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN);
    remove_tool_tile = lv_obj_create(nozzle_tiles.get_container());
    lv_obj_set_size(remove_tool_tile, SensorContainer::tile_width(),
                    78 * ((double)lv_disp_get_physical_hor_res(NULL) / 800.0));
    lv_obj_set_style_pad_all(remove_tool_tile, 0, 0);
    lv_obj_set_style_border_side(remove_tool_tile, LV_BORDER_SIDE_BOTTOM, 0);
    lv_obj_set_style_border_opa(remove_tool_tile, LV_OPA_TRANSP, 0);
    lv_obj_set_style_opa(remove_tool_tile, LV_OPA_50, LV_STATE_DISABLED);
    lv_obj_clear_flag(remove_tool_tile, LV_OBJ_FLAG_SCROLLABLE);

    lv_obj_t *icon = lv_label_create(remove_tool_tile);
    lv_label_set_text(icon, LV_SYMBOL_EJECT);
    lv_obj_set_style_text_font(icon, &notosemi_20, 0);
    lv_obj_align(icon, LV_ALIGN_CENTER, 0, -13);

    lv_obj_t *label = lv_label_create(remove_tool_tile);
    lv_label_set_text(label, _("Remove"));
    lv_obj_set_style_text_font(label, &notosemi_20, 0);
    lv_obj_set_style_text_letter_space(label, -2, 0);
    lv_obj_align(label, LV_ALIGN_CENTER, 0, 13);
    lv_obj_add_event_cb(remove_tool_tile, &ExtruderPanel::_handle_callback, LV_EVENT_SHORT_CLICKED, this);
  }
  set_print_locked(State::print_active());
}
#endif
