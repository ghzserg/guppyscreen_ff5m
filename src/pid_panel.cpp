#include "pid_panel.h"
#include "config.h"
#include "nav.h"
#include "state.h"
#include "spdlog/spdlog.h"

LV_IMG_DECLARE(extruder);
LV_IMG_DECLARE(bed);
LV_IMG_DECLARE(pid_extruder_img);
LV_IMG_DECLARE(pid_bed_img);
LV_IMG_DECLARE(clear_nozzle_img);
LV_IMG_DECLARE(load_cell_tare_img);
LV_IMG_DECLARE(heater);

PidPanel::PidPanel(KWebSocketClient &c, std::mutex &l)
  : NotifyConsumer(l)
  , ws(c)
  , cont(lv_obj_create(Nav::get().content()))
  , numpad(Numpad(cont))
  , active_tool_id(0)
  , total_tools(1)
  , temp_cont(lv_obj_create(cont))
  , tools_btnmatrix(NULL)
  , extruder_temp(ws, temp_cont, &extruder, 150,
#ifdef GUPPY_FF5M
          "T0",
#else
          _("Extruder") /* "Экструдер" */,
#endif
          lv_palette_main(LV_PALETTE_RED), true, true, numpad, "extruder", nullptr, nullptr, true)
  , heater_bed_temp(ws, temp_cont, &bed, 150,
          _("Bed") /* "Стол" */, lv_palette_main(LV_PALETTE_PURPLE), true, true, numpad,
 BED, nullptr, nullptr, true)
  , weight_temp(ws, temp_cont, &heater, 150,
          _("Weight") /* "Вес" */, lv_palette_main(LV_PALETTE_ORANGE), false, false, numpad, WEIGHT, nullptr, nullptr, true)
  , pid_extruder_btn(cont, &pid_extruder_img, _("PID Extruder") /* "PID Экструдера" */, &PidPanel::_handle_callback, this)
  , pid_bed_btn(cont, &pid_bed_img, _("PID Bed") /* "PID Стола" */, &PidPanel::_handle_callback, this)
  , clear_nozzle_btn(cont, &clear_nozzle_img, _("Clear nozzle") /* "Очистить сопло" */, &PidPanel::_handle_callback, this)
  , load_cell_tare_btn(cont, &load_cell_tare_img, _("Load Cell") /* "Сбросить вес" */, &PidPanel::_handle_callback, this)
#ifdef GUPPY_FF5M
  , nozzle_tiles(ws, temp_cont, numpad)
#endif
{
  lv_obj_move_background(cont);

  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(cont, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_all(cont, 0, 0);

  lv_obj_clear_flag(temp_cont, LV_OBJ_FLAG_SCROLLABLE);

  lv_obj_set_size(temp_cont, LV_PCT(50), LV_PCT(62));
  lv_obj_set_style_pad_top(temp_cont, 4, 0);
  lv_obj_set_style_pad_bottom(temp_cont, 0, 0);

  lv_obj_set_style_pad_all(temp_cont, 0, 0);

  lv_obj_set_flex_flow(temp_cont, LV_FLEX_FLOW_ROW_WRAP);
#ifdef GUPPY_FF5M
  // The sensors as Home's tiles; create_nozzle_tiles puts them where Home's are.
  for (SensorContainer *s : {&extruder_temp, &heater_bed_temp, &weight_temp}) {
    s->as_tile();
  }
  lv_obj_set_style_pad_row(temp_cont, SensorContainer::tile_gap(), 0);
  lv_obj_set_style_pad_column(temp_cont, SensorContainer::tile_gap(), 0);
#endif
#ifdef GUPPY_FF5M
  lv_obj_set_grid_cell(temp_cont, LV_GRID_ALIGN_START, 0, 2, LV_GRID_ALIGN_STRETCH, 0, 2);
#else
  lv_obj_set_grid_cell(temp_cont, LV_GRID_ALIGN_START, 0, 2, LV_GRID_ALIGN_START, 0, 2);
#endif

  extruder_temp.update_target(245);
  heater_bed_temp.update_target(80);

  // Создание матрицы кнопок выбора инструментов (T0, T1, T2, T3)
  static const char * btnm_map[] = {"T0", "T1", "T2", "T3", ""};
  tools_btnmatrix = lv_btnmatrix_create(temp_cont);
  lv_btnmatrix_set_map(tools_btnmatrix, btnm_map);
  lv_btnmatrix_set_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_CHECKABLE);
  lv_btnmatrix_set_one_checked(tools_btnmatrix, true);
  lv_btnmatrix_set_btn_ctrl(tools_btnmatrix, active_tool_id, LV_BTNMATRIX_CTRL_CHECKED);
  lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN); // По умолчанию скрыто, покажем если экструдеров > 1
  lv_obj_add_event_cb(tools_btnmatrix, &PidPanel::_handle_callback, LV_EVENT_VALUE_CHANGED, this);

  lv_obj_clear_flag(tools_btnmatrix, LV_OBJ_FLAG_FLOATING);
  lv_obj_set_size(tools_btnmatrix, 180, 40);
  lv_obj_set_style_pad_top(tools_btnmatrix, 15, 0);
  lv_obj_set_style_pad_column(tools_btnmatrix, 10, 0);
  lv_obj_set_style_pad_all(tools_btnmatrix, 2, 0);

#ifdef GUPPY_FF5M
  // Два компактных ряда плиток и кнопок, остальная высота — графику.
  const lv_coord_t action_row = 106 * lv_disp_get_physical_ver_res(NULL) / 480;
  static lv_coord_t grid_main_row_dsc[] = {action_row, action_row, LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
#else
  static lv_coord_t grid_main_row_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
#endif
  static lv_coord_t grid_main_col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_FR(1),
      LV_GRID_TEMPLATE_LAST};

  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_height(cont, LV_PCT(100));

  lv_obj_set_flex_grow(cont, 1);
  lv_obj_set_grid_dsc_array(cont, grid_main_col_dsc, grid_main_row_dsc);

  lv_obj_set_style_pad_top(cont, 0, 0);
  lv_obj_set_style_pad_bottom(cont, 0, 0);

  lv_obj_set_grid_cell(pid_extruder_btn.get_container(),          LV_GRID_ALIGN_CENTER, 2, 1, LV_GRID_ALIGN_CENTER, 0, 1);
  lv_obj_set_grid_cell(pid_bed_btn.get_container(),               LV_GRID_ALIGN_CENTER, 3, 1, LV_GRID_ALIGN_CENTER, 0, 1);
  lv_obj_set_grid_cell(clear_nozzle_btn.get_container(),          LV_GRID_ALIGN_CENTER, 2, 1, LV_GRID_ALIGN_CENTER, 1, 1);
  lv_obj_set_grid_cell(load_cell_tare_btn.get_container(),        LV_GRID_ALIGN_CENTER, 3, 1, LV_GRID_ALIGN_CENTER, 1, 1);
#ifdef GUPPY_FF5M
  lv_obj_add_event_cb(heater_bed_temp.get_sensor(), [](lv_event_t *e) {
    auto *panel = (PidPanel *)lv_event_get_user_data(e);
    if (!panel->nozzle_tiles.empty()) {
      panel->bed_selected = true;
      panel->nozzle_tiles.tile(panel->nozzle_tiles.selected())->highlight(false);
    }
  }, LV_EVENT_SHORT_CLICKED, this);
#endif
  ws.register_notify_update(this);
}

PidPanel::~PidPanel() {
  ws.unregister_notify_update(this);
  extruder_temp.attach_series(nullptr, nullptr);
  heater_bed_temp.attach_series(nullptr, nullptr);
  weight_temp.attach_series(nullptr, nullptr);
  if (cont != NULL) {
    lv_obj_del(cont);
    cont = NULL;
  }
}

void PidPanel::consume(json &j) {
  std::lock_guard<std::mutex> lock(lv_lock);
  static bool dump_done = false;
  static int last_rendered_tool_id = -99;

  // Инициализация при первом проходе (получаем общее количество и текущий активный инструмент)
  if (!dump_done) {
    dump_done = true;
    State *state = State::get_instance();

    auto v_tools = state->get_data("/printer_state/zmod_color/total_tools"_json_pointer);
    if (!v_tools.is_null()) {
      total_tools = v_tools.template get<int>();
    }

    auto v_active = state->get_data("/printer_state/zmod_color/active_tool_id"_json_pointer);
    if (!v_active.is_null()) {
      active_tool_id = v_active.template get<int>();
      if (active_tool_id >= 0 && active_tool_id < total_tools) {
        last_rendered_tool_id = active_tool_id;
        lv_btnmatrix_set_btn_ctrl(tools_btnmatrix, active_tool_id, LV_BTNMATRIX_CTRL_CHECKED);
      } else {
        lv_btnmatrix_clear_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_CHECKED);
      }
    }

#ifndef GUPPY_FF5M  // FF5M: the nozzles' tiles select the nozzle
    if (total_tools > 1) {
      lv_obj_clear_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN);
    } else {
      lv_obj_add_flag(tools_btnmatrix, LV_OBJ_FLAG_HIDDEN);
    }
#endif
  }

  // Обновление активного инструмента из входящего сокета
  auto zmod_active = j["/params/0/zmod_color/active_tool_id"_json_pointer];
  if (!zmod_active.is_null()) {
    active_tool_id = zmod_active.template get<int>();
    if (active_tool_id >= 0 && active_tool_id < total_tools) {
      if (active_tool_id != last_rendered_tool_id) {
        last_rendered_tool_id = active_tool_id;
      }
      lv_btnmatrix_set_btn_ctrl(tools_btnmatrix, active_tool_id, LV_BTNMATRIX_CTRL_CHECKED);
    } else {
      last_rendered_tool_id = -99;
      lv_btnmatrix_clear_btn_ctrl_all(tools_btnmatrix, LV_BTNMATRIX_CTRL_CHECKED);
    }
  }

  json temp_value;
#ifdef GUPPY_FF5M
  if (!nozzle_tiles.empty()) {  // the extruder's tile is hidden
    if (!nozzle_picked && !bed_selected) nozzle_tiles.show_selected(active_tool_id);  // at first, the printer's tool
    nozzle_tiles.update(j, false);  // their targets: the calibration temperature
    if (temp_chart) {
      extruder_temp.update_series(nozzle_tiles.tile(chart_selected_nozzle())->get_value());
    }
  } else
#endif
  {
    // Вычисляем системное имя текущего нагревателя экструдера (extruder, extruder1, extruder2...)
    int effective_id = (active_tool_id >= 0) ? active_tool_id : 0;
    std::string ext_name = "extruder" + (effective_id > 0 ? std::to_string(effective_id) : "");

    // Динамически запрашиваем температуру для активного экструдера
    temp_value = j[json::json_pointer("/params/0/" + ext_name + "/temperature")];
    if (temp_value.is_null()) {
      temp_value = State::get_instance()->get_data(json::json_pointer("/printer_state/" + ext_name + "/temperature"));
    }

    if (!temp_value.is_null()) {
      int value = temp_value.template get<int>();
      extruder_temp.update_series(value);
      extruder_temp.update_value(value);
    }
  }

  temp_value = j["/params/0/heater_bed/temperature"_json_pointer];
  if (!temp_value.is_null()) {
    int value = temp_value.template get<int>();
    heater_bed_temp.update_series(value);
    heater_bed_temp.update_value(value);
  }

  temp_value = j["/params/0/temperature_sensor weightValue/temperature"_json_pointer];
  if (!temp_value.is_null()) {
    int value = temp_value.template get<int>();
    weight_temp.update_series(value);
    weight_temp.update_value(value);
  }
}

void PidPanel::create_chart() {
  temp_chart = lv_chart_create(cont);
  lv_obj_move_to_index(temp_chart, 2);
  lv_obj_set_size(temp_chart, LV_PCT(45), LV_PCT(40));

  lv_obj_set_style_pad_top(temp_chart, 0, 0);
  lv_obj_set_style_pad_bottom(temp_chart, 4, 0);

  lv_obj_set_style_size(temp_chart, 0, LV_PART_INDICATOR);

  lv_chart_set_range(temp_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 350);
  lv_obj_set_grid_cell(temp_chart, LV_GRID_ALIGN_END, 0, 2, LV_GRID_ALIGN_END, 2, 1);
  lv_chart_set_axis_tick(temp_chart, LV_CHART_AXIS_PRIMARY_Y, 0, 0, 6, 5, true, 50);

#ifdef GUPPY_FF5M
  SensorContainer::style_chart(temp_chart, 350);  // как на Home, диапазон выше
  // Вровень с плитками слева, такой же отступ справа. График занимает весь нижний ряд.
  const lv_coord_t inset = lv_obj_get_style_pad_left(temp_cont, 0);
  lv_obj_set_width(temp_chart, lv_obj_get_content_width(cont) - 2 * inset);
  lv_obj_set_style_translate_x(temp_chart, inset, 0);
  lv_obj_set_grid_cell(temp_chart, LV_GRID_ALIGN_START, 0, 4, LV_GRID_ALIGN_STRETCH, 2, 1);
  lv_obj_update_layout(cont);
#else
  lv_chart_set_div_line_count(temp_chart, 3, 8);
#endif
  lv_chart_set_point_count(temp_chart, 200);
  lv_chart_set_zoom_x(temp_chart, 5000);
  lv_obj_scroll_to_x(temp_chart, LV_COORD_MAX, LV_ANIM_OFF);

  for (SensorContainer *sensor : {&extruder_temp, &heater_bed_temp, &weight_temp}) {
    const auto color = lv_obj_get_style_border_color(sensor->get_sensor(), LV_PART_MAIN);
    auto *series = lv_chart_add_series(temp_chart, color, LV_CHART_AXIS_PRIMARY_Y);
    sensor->attach_series(temp_chart, series);
  }
#ifdef GUPPY_FF5M
  if (!nozzle_tiles.empty()) chart_selected_nozzle();
#endif
}

void PidPanel::foreground() {
  if (!temp_chart) create_chart();
  lv_obj_move_foreground(cont);
}

void PidPanel::handle_callback(lv_event_t *e) {
  if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
    lv_obj_t *selector = lv_event_get_target(e);
    if (selector == tools_btnmatrix) {
      uint32_t idx = lv_btnmatrix_get_selected_btn(selector);
      active_tool_id = idx;
      return;
    }
  }

  if (lv_event_get_code(e) != LV_EVENT_SHORT_CLICKED) return;

  lv_obj_t *btn = lv_event_get_current_target(e);

  if (btn != load_cell_tare_btn.get_container() && State::print_pause_active()) return;
  if (btn == pid_extruder_btn.get_container()) {
    pid_extruder_btn.disable();

    ws.gcode_script(fmt::format("PID_TUNE_EXTRUDER T={} TEMPERATURE={}", calibrated_tool(), extruder_temp.get_target_value()));

    pid_extruder_btn.enable();
  } else if (btn == pid_bed_btn.get_container()) {
    pid_bed_btn.disable();
    ws.gcode_script(fmt::format("PID_TUNE_BED TEMPERATURE={}", heater_bed_temp.get_target_value()));
    pid_bed_btn.enable();
  } else if (btn == clear_nozzle_btn.get_container()) {
    clear_nozzle_btn.disable();
    ws.gcode_script(fmt::format("CLEAR_NOZZLE T={} EXTRUDER_TEMP={} BED_TEMP={}", calibrated_tool(), extruder_temp.get_target_value(), heater_bed_temp.get_target_value()));
    clear_nozzle_btn.enable();
  } else if (btn == load_cell_tare_btn.get_container()) {
    load_cell_tare_btn.disable();
    ws.gcode_script("LOAD_CELL_TARE");
    load_cell_tare_btn.enable();
  }
}

int PidPanel::calibrated_tool() const {
#ifdef GUPPY_FF5M
  // The selected tile's, the only one's on the AD5X: its four filament
  // channels share `extruder`, whatever active_tool_id says.
  if (!nozzle_tiles.empty()) return nozzle_tiles.selected();
#endif
  return active_tool_id;
}

#ifdef GUPPY_FF5M
int PidPanel::chart_selected_nozzle() {
  // The chart's extruder line: the selected nozzle, in its tile's colour.
  int tool = nozzle_tiles.selected();
  if (tool != charted_tool) {
    if (charted_tool >= 0) {  // another nozzle's history: start afresh
      extruder_temp.clear_series();
    }
    charted_tool = tool;
    const lv_color_t color = filament_colors_enabled ?
        lv_obj_get_style_border_color(nozzle_tiles.tile(tool)->get_sensor(), LV_PART_MAIN) : nozzle_tiles.nozzle(tool)->color;
    extruder_temp.set_chart_color(color);
  }
  return tool;
}

void PidPanel::show_weight_controls(bool show) {
  for (lv_obj_t *obj : {weight_temp.get_sensor(), clear_nozzle_btn.get_container(), load_cell_tare_btn.get_container()}) {
    if (show) lv_obj_clear_flag(obj, LV_OBJ_FLAG_HIDDEN);
    else lv_obj_add_flag(obj, LV_OBJ_FLAG_HIDDEN);
  }
}

void PidPanel::set_colors(lv_color_t bed, lv_color_t weight) {
  heater_bed_temp.set_color(bed);
  weight_temp.set_color(weight);
  heater_bed_temp.set_name_colored(!filament_colors_enabled);
  weight_temp.set_name_colored(!filament_colors_enabled);
}

void PidPanel::update_filament_color(int tool, lv_color_t color, lv_opa_t opacity, bool enabled) {
  if (!nozzle_tiles.selectable()) return;
  auto *tile = nozzle_tiles.tile(tool);
  if (!tile) return;
  if (filament_colors_enabled != enabled) {
    filament_colors_enabled = enabled;
    heater_bed_temp.set_name_colored(!enabled);
    weight_temp.set_name_colored(!enabled);
  }
  const lv_color_t &configured = nozzle_tiles.nozzle(tool)->color;
  auto *obj = tile->get_sensor();
  if (lv_color_to32(lv_obj_get_style_border_color(obj, LV_PART_MAIN)) != lv_color_to32(color))
    lv_obj_set_style_border_color(obj, color, LV_PART_MAIN);
  if (lv_obj_get_style_border_opa(obj, LV_PART_MAIN) != opacity)
    lv_obj_set_style_border_opa(obj, opacity, LV_PART_MAIN);
  tile->set_name_colored(!enabled, &configured);
  if (tool == charted_tool) extruder_temp.set_chart_color(enabled ? color : configured);
}

void PidPanel::create_nozzle_tiles(const std::vector<NozzleTiles::Nozzle> &nozzles, lv_coord_t left, lv_coord_t top) {
  // The tiles where Home's are.
  lv_obj_set_style_pad_left(temp_cont, left, 0);
  lv_obj_set_style_pad_top(temp_cont, top, 0);
  lv_obj_move_to_index(nozzle_tiles.get_container(), 0);  // first, as on Home
  // With the stripe, as the bed's tile and Home's. A tap selects the nozzle
  // to calibrate (not the printer's tool) and asks for the temperature.
  nozzle_tiles.create(nozzles, extruder_temp, true, active_tool_id, [this](int tool) {
    nozzle_picked = true;
    bed_selected = false;
    nozzle_tiles.show_selected(tool);  // now, for the chart
    nozzle_tiles.tile(tool)->highlight(true);
    chart_selected_nozzle();
    numpad.set_callback([this](double v) {
      extruder_temp.update_target(v);  // what the buttons send
      nozzle_tiles.set_targets(v);
    });
    numpad.foreground_reset();
    return true;
  });
  nozzle_tiles.set_targets(extruder_temp.get_target_value());
  filament_colors_enabled = !nozzle_tiles.selectable() || Config::get_instance()->get<bool>("/use_filament_colors");
  if (!filament_colors_enabled) {
    for (const auto &nozzle : nozzles)
      nozzle_tiles.tile(nozzle.tool)->set_name_colored(true, &nozzle.color);
  }
}
#endif
