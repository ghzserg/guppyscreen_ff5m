#include "spoolman_panel.h"
#include "nav.h"
#include "utils.h"
#include "state.h"
#include <cmath>
#include <limits>
#include <algorithm>
#include <cstring>
#include "spdlog/spdlog.h"

#define SORTED_BY_ID   1 << 0
#define SORTED_BY_NAME 1 << 1
#define SORTED_BY_MAT  1 << 2
#define SORTED_BY_WT   1 << 3
#define SORTED_BY_LEN  1 << 4

SpoolmanPanel::SpoolmanPanel(KWebSocketClient &c, std::mutex &l)
  : ws(c)
  , lv_lock(l)
  , cont(lv_obj_create(Nav::get().content()))
  , spool_table(lv_table_create(cont))
  , controls(lv_obj_create(cont))
  , show_archived(lv_switch_create(controls))
  , reload_btn(lv_btn_create(controls))
  , active_id(-1)
  , sorted_by(SORTED_BY_ID)
{
  lv_obj_add_flag(cont, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_background(cont);

  lv_obj_set_size(cont, LV_PCT(100), LV_PCT(100));
  lv_obj_set_style_pad_all(cont, 0, 0);
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);

  lv_obj_set_width(spool_table, LV_PCT(100));
  lv_obj_set_flex_grow(spool_table, 1);
  lv_obj_set_style_pad_row(cont, 0, 0);

  lv_table_set_col_cnt(spool_table, 8);
  auto screen_width = Nav::content_width();  // beside the nav bar
  auto scale = (double)lv_disp_get_physical_hor_res(NULL) / 800.0;
  lv_table_set_col_width(spool_table, 0, 64 * scale); // id
  lv_table_set_col_width(spool_table, 3, 50 * scale); // color
  lv_table_set_col_width(spool_table, 6, 60 * scale); // set active
  lv_table_set_col_width(spool_table, 7, 60 * scale); // archive

  auto remain_width = screen_width - scale * (64 + 50 + 60 + 60);
  double len_field_width = 0.23 * remain_width;
  double material_width = 0.17 * remain_width;
  int name_width = remain_width - (2 * len_field_width) - material_width;
  lv_table_set_col_width(spool_table, 1, name_width); // name - product
  lv_table_set_col_width(spool_table, 2, material_width); // material
  lv_table_set_col_width(spool_table, 4, len_field_width);
  lv_table_set_col_width(spool_table, 5, len_field_width);

  // Все действия в верхней строке; таблица занимает остальную высоту.
  lv_obj_set_size(controls, LV_PCT(100), 72 * scale);
  lv_obj_set_style_pad_all(controls, 6 * scale, 0);
  lv_obj_set_style_pad_column(controls, 8 * scale, 0);
  lv_obj_clear_flag(controls, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(controls, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(controls, LV_FLEX_ALIGN_END, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_move_background(controls);

  lv_obj_set_size(show_archived, 68 * scale, 48 * scale);
  lv_obj_t *archived_label = lv_label_create(controls);
  lv_label_set_text(archived_label, _("Archived") /* "Архивные" */);
  lv_obj_move_background(archived_label);
  lv_obj_move_background(show_archived);
  lv_obj_clear_state(show_archived, LV_STATE_CHECKED);
  lv_obj_add_event_cb(show_archived, &SpoolmanPanel::_handle_spoolman_action, LV_EVENT_VALUE_CHANGED, this);

  lv_obj_set_size(reload_btn, 56 * scale, 60 * scale);
  lv_obj_t *label = lv_label_create(reload_btn);
  lv_label_set_text(label, LV_SYMBOL_REFRESH);
  lv_obj_center(label);
  lv_obj_add_event_cb(reload_btn, &SpoolmanPanel::_handle_callback, LV_EVENT_SHORT_CLICKED, this);


  lv_obj_add_event_cb(spool_table, &SpoolmanPanel::_handle_spoolman_action, LV_EVENT_VALUE_CHANGED, this);
  lv_obj_add_event_cb(spool_table, &SpoolmanPanel::_handle_spoolman_action, LV_EVENT_DRAW_PART_BEGIN, this);

  Nav::get().on_leave(cont, [this]() {
    opened = false;
    if (numpad) numpad->forget(this);
    lv_obj_add_flag(cont, LV_OBJ_FLAG_HIDDEN);
  });

  ws.register_method_callback("notify_active_spool_set",
                              "SpoolmanPanel",
                              [this](json& d) { this->handle_active_id_update(d); });

}

SpoolmanPanel::~SpoolmanPanel() {
  numpad.reset();
  if (cont != NULL) {
    lv_obj_del(cont);
    cont = NULL;
  }
}

void SpoolmanPanel::init() {
  const auto components = State::get_instance()->get_data_copy("/server_info/components"_json_pointer);
  if (!components.is_array() || std::find(components.begin(), components.end(), "spoolman") == components.end()) return;
  json param = {
    { "request_method", "GET" },
    { "path", "/v1/spool?allow_archived=true" },
  };

  ws.send_jsonrpc("server.spoolman.proxy", param, [this](json &d) {
    const auto result = d.contains("result") ? std::move(d["result"]) : json();
    const auto &s = result.is_object() && result.contains("response") ? result.at("response") : result;
    std::lock_guard<std::mutex> lock(lv_lock);
    spools.clear();
    if (!s.is_array()) {
      refresh_lanes();
      redraw_spools();
      return;
    }
    for (const auto &e : s) {
      if (e.contains("id") && e["id"].is_number_integer() && e["id"].get<int64_t>() > 0 &&
          e["id"].get<int64_t>() <= std::numeric_limits<int>::max()) {
        spools.emplace(e["id"].get<uint32_t>(), e);
      }
    }
    refresh_lanes();
    redraw_spools();
  });

  ws.send_jsonrpc("server.spoolman.get_spool_id", [this](json &d) {
    if (!d.contains("/result/spool_id"_json_pointer)) return;
    std::lock_guard<std::mutex> lock(lv_lock);
    const auto &v = d.at("/result/spool_id"_json_pointer);
    active_id = v.is_number_integer() ? v.get<int>() : -1;
    if (!afc_mode) redraw_spools();
  });
}

void SpoolmanPanel::foreground() {
  opened = true;
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_HIDDEN);
  lv_obj_move_foreground(cont);
  refresh_lanes();
  const auto components = State::get_instance()->get_data_copy("/server_info/components"_json_pointer);
  if (components.is_array() && std::find(components.begin(), components.end(), "spoolman") != components.end()) {
    init();
    query_lanes();
  }
}

void SpoolmanPanel::redraw_spools() {
  std::vector<json> sorted_spools;
  KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [](json &a, json &b) {
    return a["id"].get<uint32_t>() < b["id"].get<uint32_t>();
  });
  sorted_by = SORTED_BY_ID;
  populate_spools(sorted_spools);
}

void SpoolmanPanel::refresh_lanes() {
  if (!opened) return;
  auto *state = State::get_instance();
  const auto objects = state->get_data_copy("/printer_objs/objects"_json_pointer);
  const auto components = state->get_data_copy("/server_info/components"_json_pointer);
  const bool mode = objects.is_array() && std::find(objects.begin(), objects.end(), "AFC") != objects.end() &&
      std::find(objects.begin(), objects.end(), "zmod_color") != objects.end() &&
      components.is_array() && std::find(components.begin(), components.end(), "spoolman") != components.end();
  const bool mode_changed = afc_mode != mode;
  afc_mode = mode;
  if (!mode) {
    if (lane_controls) lv_obj_add_flag(lane_controls, LV_OBJ_FLAG_HIDDEN);
    if (mode_changed) {
      lanes.clear();
      lane_names = nullptr;
      lanes_ready = false;
      lane_options.clear();
      redraw_spools();
    }
    return;
  }

  if (!lane_controls) {
    const auto scale = (double)lv_disp_get_physical_hor_res(NULL) / 800.0;
    lane_controls = lv_obj_create(controls);
    lv_obj_set_size(lane_controls, 0, LV_PCT(100));
    lv_obj_set_flex_grow(lane_controls, 1);
    lv_obj_set_style_pad_all(lane_controls, 0, 0);
    lv_obj_set_style_pad_column(lane_controls, 6 * scale, 0);
    lv_obj_set_style_border_width(lane_controls, 0, 0);
    lv_obj_set_style_bg_opa(lane_controls, LV_OPA_TRANSP, 0);
    lv_obj_clear_flag(lane_controls, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_flex_flow(lane_controls, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(lane_controls, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_move_background(lane_controls);
    lane_select = lv_dropdown_create(lane_controls);
    lv_obj_set_width(lane_select, 0);
    lv_obj_set_height(lane_select, 60 * scale);
    lv_obj_set_flex_grow(lane_select, 1);
    lv_obj_t *list = lv_dropdown_get_list(lane_select);
    lv_obj_set_style_text_line_space(list, 32 * scale, LV_PART_MAIN);
    lv_obj_set_style_text_line_space(list, 32 * scale, LV_PART_SELECTED);
    lv_obj_set_style_max_height(list, 360 * scale, LV_PART_MAIN);
    lv_obj_add_event_cb(lane_select, &SpoolmanPanel::_handle_spoolman_action, LV_EVENT_VALUE_CHANGED, this);
    id_btn = lv_btn_create(lane_controls);
    lv_obj_set_size(id_btn, 60 * scale, 60 * scale);
    lv_obj_t *label = lv_label_create(id_btn);
    lv_label_set_text(label, "ID");
    lv_obj_center(label);
    lv_obj_add_event_cb(id_btn, &SpoolmanPanel::_handle_callback, LV_EVENT_SHORT_CLICKED, this);
    clear_btn = lv_btn_create(lane_controls);
    lv_obj_set_size(clear_btn, 56 * scale, 60 * scale);
    label = lv_label_create(clear_btn);
    lv_label_set_text(label, LV_SYMBOL_CLOSE);
    lv_obj_center(label);
    lv_obj_add_event_cb(clear_btn, &SpoolmanPanel::_handle_callback, LV_EVENT_SHORT_CLICKED, this);
  }
  lv_obj_clear_flag(lane_controls, LV_OBJ_FLAG_HIDDEN);

  const auto selected = lv_dropdown_get_selected(lane_select);
  const std::string previous = selected < lanes.size() ? lanes[selected].first : "";
  std::vector<std::pair<std::string, int>> current;
  std::string options;
  const auto names = state->get_data_copy("/printer_state/AFC/lanes"_json_pointer);
  const bool names_changed = !lane_names.is_null() && lane_names != names;
  lane_names = names;
  lanes_ready = names.is_array();
  if (names.is_array()) {
    for (const auto &name : names) {
      if (!name.is_string()) continue;
      const auto lane = name.get<std::string>();
      if (lane.size() <= 4 || lane.compare(0, 4, "lane") != 0 ||
          lane.find_first_not_of("0123456789", 4) != std::string::npos) continue;
      const auto data = state->get_data_copy(json::json_pointer("/printer_state/AFC_lane " + lane));
      if (!data.is_object()) {
        lanes_ready = false;
        continue;
      }
      const auto sid = data.find("spool_id");
      const int id = sid != data.end() && sid->is_number_integer() ? sid->get<int>() : 0;
      current.emplace_back(lane, id);
      if (!options.empty()) options += '\n';
      options += "S" + lane.substr(4) + ": ";
      if (id > 0) {
        options += "#" + std::to_string(id);
        const auto spool = spools.find(id);
        if (spool != spools.end()) {
          const auto &s = spool->second;
          if (s.contains("/filament/material"_json_pointer) && s.at("/filament/material"_json_pointer).is_string())
            options += " " + s.at("/filament/material"_json_pointer).get<std::string>();
          if (s.contains("remaining_weight") && s.at("remaining_weight").is_number())
            options += fmt::format(" {:.0f} g", s.at("remaining_weight").get<double>());
        }
      } else {
        options += "--";
      }
    }
  }
  const bool changed = mode_changed || current != lanes;
  lanes = std::move(current);
  if (options != lane_options || mode_changed) {
    lane_options = std::move(options);
    lv_dropdown_set_options(lane_select, lane_options.c_str());
    for (size_t i = 0; i < lanes.size(); ++i)
      if (lanes[i].first == previous) lv_dropdown_set_selected(lane_select, i);
  }
  const bool locked = !lanes_ready || lanes.empty() || State::print_active();
  if (locked) {
    lv_obj_add_state(id_btn, LV_STATE_DISABLED);
    lv_obj_add_state(clear_btn, LV_STATE_DISABLED);
    if (numpad) numpad->forget(this);
  } else {
    lv_obj_clear_state(id_btn, LV_STATE_DISABLED);
    lv_obj_clear_state(clear_btn, LV_STATE_DISABLED);
  }
  if (changed) redraw_spools();
  if (names_changed && !lanes_ready) query_lanes();
}

// Запрашиваем новые lane при открытии/обновлении, если IFS Jacker изменил число слотов.
void SpoolmanPanel::query_lanes() {
  if (!afc_mode) return;
  const auto names = State::get_instance()->get_data_copy("/printer_state/AFC/lanes"_json_pointer);
  if (!names.is_array()) return;
  json objects = {{"AFC", nullptr}};
  for (const auto &name : names)
    if (name.is_string()) objects["AFC_lane " + name.get<std::string>()] = nullptr;
  ws.send_jsonrpc("printer.objects.query", {{"objects", objects}}, [this](json &d) {
    if (!d.contains("/result/status"_json_pointer)) return;
    std::lock_guard<std::mutex> lock(lv_lock);
    State::get_instance()->set_data("printer_state", d, "/result/status");
    refresh_lanes();
  });
}

bool SpoolmanPanel::can_assign(const std::string &lane, int id) {
  if (!opened || !afc_mode || !lanes_ready || State::print_active()) return false;
  const auto state = State::get_instance()->get_data_copy("/printer_state/print_stats/state"_json_pointer);
  if (!state.is_string()) return false;
  if (std::none_of(lanes.begin(), lanes.end(), [&](const auto &l) { return l.first == lane; })) return false;
  if (id == 0) return true;
  const auto spool = spools.find(id);
  return spool != spools.end() && !spool->second.value("archived", false) &&
      std::none_of(lanes.begin(), lanes.end(), [&](const auto &l) { return l.first != lane && l.second == id; });
}

void SpoolmanPanel::assign_spool(std::string lane, int id) {
  refresh_lanes();
  if (!can_assign(lane, id)) {
    if (id > 0 && opened && afc_mode && !State::print_active()) {
      auto *msg = lv_msgbox_create(NULL, NULL, fmt::format(LV_SYMBOL_WARNING " ID #{}", id).c_str(), NULL, true);
      lv_obj_center(msg);
    }
    return;
  }
  ButtonContainer::confirm(fmt::format("S{}: {}", lane.substr(4), id ? "#" + std::to_string(id) : "--"),
      [this, lane, id]() {
        refresh_lanes();
        if (!can_assign(lane, id)) return;
        ws.gcode_script(fmt::format("SET_SPOOL_ID LANE={} SPOOL_ID={}", lane, id), [this](json &d) {
          std::lock_guard<std::mutex> lock(lv_lock);
          if (d.contains("error")) {
            spdlog::warn("SET_SPOOL_ID: {}", d.dump());
            if (opened) {
              auto *msg = lv_msgbox_create(NULL, NULL, LV_SYMBOL_WARNING " SET_SPOOL_ID", NULL, true);
              lv_obj_center(msg);
            }
          }
          if (opened) query_lanes();
        });
      });
}

void SpoolmanPanel::populate_spools(std::vector<json> &sorted_spools) {
  lv_table_set_cell_value(spool_table, 0, 0, "ID");
  lv_table_set_cell_value(spool_table, 0, 1, _("Name") /* "Имя" */);
  lv_table_set_cell_value(spool_table, 0, 2, "MAT");
  lv_table_set_cell_value(spool_table, 0, 4, _("Remain\nWeight") /* "Осталось\nВес" */);
  lv_table_set_cell_value(spool_table, 0, 5, _("Remain\nLength") /* "Осталось\nДлина" */);

  bool skip_archive = !lv_obj_has_state(show_archived, LV_STATE_CHECKED);

  size_t row_idx = 1;
  for (auto &el : sorted_spools) {
    spdlog::trace("spool {}", el.dump());
    bool is_archived = el.value("archived", false);
    if (skip_archive && is_archived) {
      continue;
    }

    auto id = el["/id"_json_pointer].template get<uint32_t>();
    const auto selected = afc_mode ? lv_dropdown_get_selected(lane_select) : 0;
    bool is_active = afc_mode ? selected < lanes.size() && id == lanes[selected].second : id == active_id;

    auto vendor_json = el["/filament/vendor/name"_json_pointer];
    auto vendor = vendor_json.is_string() ? vendor_json.template get<std::string>() : "";

    auto filament_name_json =  el["/filament/name"_json_pointer];
    auto filament_name = filament_name_json.is_string() ? filament_name_json.template get<std::string>() : "";

    auto material_json = el["/filament/material"_json_pointer];
    auto material = material_json.is_string() ? material_json.template get<std::string>(): "";

    auto remaining_weight_json = el["/remaining_weight"_json_pointer];
    auto remaining_weight = remaining_weight_json.is_number() ? remaining_weight_json.template get<double>() : 0.0;

    auto remaining_len_json = el["/remaining_length"_json_pointer];
    auto remaining_len = remaining_len_json.is_number()
    ? remaining_len_json.template get<double>() / 1000 // mm to m;
    : 0.0;

    lv_table_set_cell_value(spool_table, row_idx, 0, std::to_string(id).c_str());
    lv_table_set_cell_value(spool_table, row_idx, 1,
                            fmt::format("{} - {}", vendor, filament_name).c_str());
    lv_table_set_cell_value(spool_table, row_idx, 2, material.c_str());
    lv_table_set_cell_value(spool_table, row_idx, 3, "");

    lv_table_set_cell_value(spool_table, row_idx, 4, (remaining_weight_json.is_number() ? fmt::format("{:.1f} g", remaining_weight) : "--").c_str());
    lv_table_set_cell_value(spool_table, row_idx, 5, (remaining_len_json.is_number() ? fmt::format("{:.1f} m", remaining_len) : "--").c_str());

    lv_table_clear_cell_ctrl(spool_table, row_idx, 6, LV_TABLE_CELL_CTRL_MERGE_RIGHT);

    lv_table_set_cell_value(spool_table, row_idx, 7, "");
    if (afc_mode) {
      auto assigned = std::find_if(lanes.begin(), lanes.end(), [id](const auto &l) { return l.second == id; });
      lv_table_set_cell_value(spool_table, row_idx, 6, is_active ? LV_SYMBOL_OK :
          !is_archived && assigned == lanes.end() ? LV_SYMBOL_PLAY : "");
      if (assigned != lanes.end())
        lv_table_set_cell_value(spool_table, row_idx, 7, ("S" + assigned->first.substr(4)).c_str());
    } else {
      if (is_archived) {
        lv_table_set_cell_value(spool_table, row_idx, 7, LV_SYMBOL_UPLOAD);
      } else if (!is_active) {
        // prevent archiving active spool
        lv_table_set_cell_value(spool_table, row_idx, 7, LV_SYMBOL_DRIVE);
      }
      if (is_active) {
        lv_table_add_cell_ctrl(spool_table, row_idx, 6, LV_TABLE_CELL_CTRL_MERGE_RIGHT);
        lv_table_set_cell_value(spool_table, row_idx, 6, "(active)");
      } else {
        lv_table_set_cell_value(spool_table, row_idx, 6, is_archived ? "" : LV_SYMBOL_PLAY);
      }
    }
    row_idx++;
  }
  lv_table_set_row_cnt(spool_table, row_idx);
}

void SpoolmanPanel::handle_active_id_update(json &j) {
  if (!j.contains("/params/0/spool_id"_json_pointer)) return;
  std::lock_guard<std::mutex> lock(lv_lock);
  const auto &v = j.at("/params/0/spool_id"_json_pointer);
  active_id = v.is_number_integer() ? v.get<int>() : -1;
  if (!afc_mode) redraw_spools();
}

void SpoolmanPanel::handle_callback(lv_event_t *event) {
  lv_obj_t *btn = lv_event_get_current_target(event);
  if (btn == reload_btn) {
    spdlog::trace("spoolman reload button pressed");
    init();
    query_lanes();
  } else if (afc_mode && (btn == id_btn || btn == clear_btn)) {
    refresh_lanes();
    const auto selected = lv_dropdown_get_selected(lane_select);
    if (selected >= lanes.size() || State::print_active()) return;
    const auto lane = lanes[selected].first;
    if (btn == clear_btn) {
      assign_spool(lane, 0);
    } else {
      if (!numpad) numpad = std::make_unique<Numpad>(cont, true);
      numpad->foreground_reset();
      numpad->set_close_callback(this, []() {});
      numpad->set_callback([this, lane](double id) {
        if (id > 0 && id <= std::numeric_limits<int>::max() && std::floor(id) == id) {
          auto target = lane;
          assign_spool(std::move(target), static_cast<int>(id));
        }
      });
    }
  }
}

void SpoolmanPanel::handle_spoolman_action(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);
  if(code == LV_EVENT_VALUE_CHANGED) {
    lv_obj_t *clicked = lv_event_get_target(e);
    if (clicked == lane_select) {
      if (numpad) numpad->forget(this);
      redraw_spools();
      return;
    }
    if (clicked == show_archived) {
      std::vector<json> sorted_spools;
      KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [](json &a, json &b) {
        return a["id"].template get<uint32_t>() < b["id"].template get<uint32_t>();
      });
      sorted_by = SORTED_BY_ID;

      populate_spools(sorted_spools);
      return;
    }

    uint16_t row;
    uint16_t col;

    lv_table_get_selected_cell(spool_table, &row, &col);
    uint16_t row_count = lv_table_get_row_cnt(spool_table);
    if (row == LV_TABLE_CELL_NONE || col == LV_TABLE_CELL_NONE || row >= row_count) {
      return;
    }

    if (row == 0) {
      if (col == 0) {
        // sort by id
        bool reversed = sorted_by & SORTED_BY_ID;
        std::vector<json> sorted_spools;
        KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [reversed](json &a, json &b) {
          auto x = a["/id"_json_pointer].template get<uint32_t>();
          auto y = b["/id"_json_pointer].template get<uint32_t>();

          return reversed ? x > y : y > x;
        });

        sorted_by = (sorted_by ^ SORTED_BY_ID) & SORTED_BY_ID;

        populate_spools(sorted_spools);

      } else if (col == 1) {
        // sort by name
        bool reversed = sorted_by & SORTED_BY_NAME;
        std::vector<json> sorted_spools;
        KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [reversed](json &a, json &b) {
          auto vendor = (a["/filament/vendor/name"_json_pointer].is_string() ? a["/filament/vendor/name"_json_pointer].get<std::string>() : "");
          auto filament_name = (a["/filament/name"_json_pointer].is_string() ? a["/filament/name"_json_pointer].get<std::string>() : "");
          auto x = fmt::format("{} - {}", vendor, filament_name);

          vendor = (b["/filament/vendor/name"_json_pointer].is_string() ? b["/filament/vendor/name"_json_pointer].get<std::string>() : "");
          filament_name = (b["/filament/name"_json_pointer].is_string() ? b["/filament/name"_json_pointer].get<std::string>() : "");
          auto y = fmt::format("{} - {}", vendor, filament_name);

          return reversed ? x > y : y > x;
        });
        sorted_by = (sorted_by ^ SORTED_BY_NAME) & SORTED_BY_NAME;

        populate_spools(sorted_spools);

      } else if (col == 2) {
        // sort by material
        bool reversed = sorted_by & SORTED_BY_MAT;
        std::vector<json> sorted_spools;
        KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [reversed](json &a, json &b) {
          auto x = (a["/filament/material"_json_pointer].is_string() ? a["/filament/material"_json_pointer].get<std::string>() : "");
          auto y = (b["/filament/material"_json_pointer].is_string() ? b["/filament/material"_json_pointer].get<std::string>() : "");

          return reversed ? x > y : y > x;
        });
        sorted_by = (sorted_by ^ SORTED_BY_MAT) & SORTED_BY_MAT;

        populate_spools(sorted_spools);

      } else if (col == 3) {
        // sort by color
        // TODO: calculate color distance

      } else if (col == 4) {
        // sort by weight
        bool reversed = sorted_by & SORTED_BY_WT;
        std::vector<json> sorted_spools;
        KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [reversed](json &a, json &b) {
          auto x = (a["/remaining_weight"_json_pointer].is_number() ? a["/remaining_weight"_json_pointer].get<double>() : 0.0);
          auto y = (b["/remaining_weight"_json_pointer].is_number() ? b["/remaining_weight"_json_pointer].get<double>() : 0.0);

          return reversed ? x > y : y > x;
        });
        sorted_by = (sorted_by ^ SORTED_BY_WT) & SORTED_BY_WT;

        populate_spools(sorted_spools);

      } else if (col == 5) {
        // sort by length
        bool reversed = sorted_by & SORTED_BY_LEN;
        std::vector<json> sorted_spools;
        KUtils::sort_map_values<uint32_t, json>(spools, sorted_spools, [reversed](json &a, json &b) {
          auto x = (a["/remaining_length"_json_pointer].is_number() ? a["/remaining_length"_json_pointer].get<double>() : 0.0);
          auto y = (b["/remaining_length"_json_pointer].is_number() ? b["/remaining_length"_json_pointer].get<double>() : 0.0);
          return reversed ? x > y : y > x;
        });
        sorted_by = (sorted_by ^ SORTED_BY_LEN) & SORTED_BY_LEN;

        populate_spools(sorted_spools);

      }
    }

    if (row == 0) return;
    const char *selected = lv_table_get_cell_value(spool_table, row, col);
    const char *spool_id = lv_table_get_cell_value(spool_table, row, 0);
    spdlog::trace("selected {}, {}, value {}", row, col, spool_id);
    if (row != 0) {
      if (afc_mode) {
        const auto lane = lv_dropdown_get_selected(lane_select);
        if (col == 6 && selected && std::strcmp(selected, LV_SYMBOL_PLAY) == 0 && lane < lanes.size())
          assign_spool(lanes[lane].first, std::stoi(spool_id));
        return;
      }
      if (col == 6 && selected != NULL && strlen(selected) != 0
          && std::memcmp(LV_SYMBOL_PLAY, selected, 3) == 0) {
        // set active spool
        int id = std::stoi(spool_id);
        spdlog::trace("set active spool id {}", id);
        json param = {
          {"spool_id", id}
        };

        ws.send_jsonrpc("server.spoolman.post_spool_id", param);

      }

      if (col == 7 && selected != NULL && strlen(selected) != 0) {
        if (std::memcmp(LV_SYMBOL_DRIVE, selected, 3) == 0) {
          // archive
          json param = {
            { "request_method", "PATCH" },
            { "path", fmt::format("/v1/spool/{}", spool_id) },
            { "body", {
                { "archived", true }
              }
            }
          };

          ws.send_jsonrpc("server.spoolman.proxy", param, [this](json &d) {
            this->init();
          });
        } else if (std::memcmp(LV_SYMBOL_UPLOAD, selected, 3) == 0) {
          // unarchive
          json param = {
            { "request_method", "PATCH" },
            { "path", fmt::format("/v1/spool/{}", spool_id) },
            { "body", {
                { "archived", false }
              }
            }
          };

          ws.send_jsonrpc("server.spoolman.proxy", param, [this](json &d) {
            this->init();
          });
        }
      }

    }
  } else if (code == LV_EVENT_DRAW_PART_BEGIN) {
    lv_obj_draw_part_dsc_t * dsc = lv_event_get_draw_part_dsc(e);
    if(dsc->part == LV_PART_ITEMS) {
      uint32_t row = dsc->id /  lv_table_get_col_cnt(spool_table);
      uint32_t col = dsc->id - row * lv_table_get_col_cnt(spool_table);

      if(row == 0) {
        dsc->label_dsc->align = LV_TEXT_ALIGN_CENTER;
        dsc->rect_dsc->bg_color = lv_color_mix(lv_theme_get_color_primary(spool_table),
                                               dsc->rect_dsc->bg_color, LV_OPA_20);
        dsc->rect_dsc->bg_opa = LV_OPA_COVER;
      }

      if (row != 0 && col == 3) {
        const char *spool_id = lv_table_get_cell_value(spool_table, row, 0);
        if (!spool_id || !*spool_id) return;
        uint32_t id = std::stoi(spool_id);
        const auto &spool = spools.find(id);
        if (spool != spools.end()) {
          auto &c = spool->second["/filament/color_hex"_json_pointer];
          if (c.is_string()) {
            const auto hex = c.get<std::string>();
            if (hex.size() == 6 && hex.find_first_not_of("0123456789abcdefABCDEF") == std::string::npos)
              dsc->rect_dsc->bg_color = lv_color_hex(std::stoul(hex, nullptr, 16));
          }
        }
      }

      if((row != 0 && row % 2) == 0) {
        dsc->rect_dsc->bg_color = lv_color_mix(lv_palette_main(LV_PALETTE_GREY),
                                               dsc->rect_dsc->bg_color, LV_OPA_10);
        dsc->rect_dsc->bg_opa = LV_OPA_COVER;
      }
    }
  }
}
