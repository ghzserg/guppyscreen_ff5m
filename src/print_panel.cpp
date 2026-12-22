#include "print_panel.h"
#include "nav.h"
#include "file_panel.h"
#include "state.h"
#include "utils.h"
#include "spdlog/spdlog.h"

#include <map>
#include <sstream>

LV_IMG_DECLARE(print);
LV_IMG_DECLARE(delete_img);

PrintPanel::PrintPanel(KWebSocketClient &websocket, std::mutex &lock, PrintStatusPanel &ps)
  : NotifyConsumer(lock)
  , ws(websocket)
  , files_cont(lv_obj_create(Nav::get().content()))
#ifndef GUPPY_FF5M
  , prompt_cont(lv_obj_create(lv_scr_act()))
  , msgbox(lv_obj_create(prompt_cont))
  , job_btn(lv_btn_create(msgbox))
  , cancel_btn(lv_btn_create(msgbox))
  , queue_btn(lv_btn_create(msgbox))
#endif
  , left_cont(lv_obj_create(files_cont))
  , file_table_btns(lv_obj_create(left_cont))
  , refresh_btn(lv_btn_create(file_table_btns))
  , modified_sort_btn(lv_btn_create(file_table_btns))
  , az_sort_btn(lv_btn_create(file_table_btns))
  , file_table(lv_table_create(left_cont))
  , file_view(lv_obj_create(files_cont))
  , print_btn(file_view, &print, _("Print") /* "Печать" */, &PrintPanel::_handle_print_callback, this)
  , delete_btn(file_view, &delete_img, _("Delete"), &PrintPanel::_handle_delete_callback, this)
  , root("", "", 0)
  , cur_dir(&root)
  , cur_file(NULL)
  , file_panel(file_view, websocket)
  , print_status(ps)
{
  spdlog::trace("building print panel");
  lv_obj_move_background(files_cont);
  // The Print tab: this file list when idle, the print status while printing.
  Nav::get().add_tab(Nav::PRINT, files_cont, &print);
  print_status.set_idle_screen(files_cont);
  Nav::get().on_leave(files_cont, [this]() { file_panel.uncache_thumbnail(); });

  lv_obj_set_size(files_cont, LV_PCT(100), LV_PCT(100));
  lv_obj_clear_flag(files_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(files_cont, LV_FLEX_FLOW_ROW);
  lv_obj_set_style_pad_all(files_cont, 0, 0);

  // left side cont
  lv_obj_set_size(left_cont, LV_PCT(50), LV_PCT(100));
  lv_obj_clear_flag(left_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(left_cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_pad_all(left_cont, 0, 0);

  // file view buttons
  auto set_sort_label = [](lv_obj_t *btn, const char *symbol, const char *key, const char *text) {
    lv_obj_t *label = lv_label_create(btn);
    const lv_font_t *font = lv_obj_get_style_text_font(label, LV_PART_MAIN);
    lv_font_glyph_dsc_t glyph;
    for (uint32_t i = 0; text[i];) {
      if (!lv_font_get_glyph_dsc(font, &glyph, _lv_txt_encoded_next(text, &i), 0)) {
        text = key;
        break;
      }
    }
    lv_label_set_text_fmt(label, "%s%s", symbol, text);
    lv_obj_center(label);
  };
  set_sort_label(refresh_btn, LV_SYMBOL_REFRESH, " Refresh", _(" Refresh"));
  set_sort_label(modified_sort_btn, LV_SYMBOL_LIST, " Changed", _(" Changed"));
  set_sort_label(az_sort_btn, LV_SYMBOL_LIST, " A-Z", _(" A-Z"));

  lv_obj_add_event_cb(refresh_btn, &PrintPanel::_handle_btns, LV_EVENT_SHORT_CLICKED, this);
  lv_obj_add_event_cb(modified_sort_btn, &PrintPanel::_handle_btns, LV_EVENT_SHORT_CLICKED, this);
  lv_obj_add_event_cb(az_sort_btn, &PrintPanel::_handle_btns, LV_EVENT_SHORT_CLICKED, this);

  lv_obj_set_size(file_table_btns, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(file_table_btns, 2, 0);

  lv_obj_clear_flag(file_table_btns, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(file_table_btns, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(file_table_btns, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_END);

  lv_obj_set_size(file_table, LV_PCT(100), LV_PCT(90));
  lv_table_set_col_width(file_table, 0, LV_PCT(100));
  lv_table_set_col_cnt(file_table, 1);
  lv_obj_add_event_cb(file_table, &PrintPanel::_handle_callback, LV_EVENT_ALL, this);
  lv_obj_set_scrollbar_mode(file_table, LV_SCROLLBAR_MODE_ON);
  lv_obj_set_scroll_dir(file_table, LV_DIR_TOP | LV_DIR_BOTTOM);

  lv_obj_set_size(file_view, LV_PCT(50), LV_PCT(100));
  lv_obj_clear_flag(file_view, LV_OBJ_FLAG_SCROLLABLE);

  static lv_coord_t grid_main_row_dsc[] = {LV_GRID_FR(8), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  static lv_coord_t grid_main_col_dsc[] = {LV_GRID_FR(1), LV_GRID_FR(1), LV_GRID_TEMPLATE_LAST};
  lv_obj_set_grid_dsc_array(file_view, grid_main_col_dsc, grid_main_row_dsc);
  lv_obj_set_grid_cell(file_panel.get_container(), LV_GRID_ALIGN_CENTER, 0, 2, LV_GRID_ALIGN_CENTER, 0, 1);
  lv_obj_set_grid_cell(print_btn.get_container(), LV_GRID_ALIGN_CENTER, 1, 1, LV_GRID_ALIGN_END, 1, 1);
  lv_obj_set_style_img_recolor(print_btn.get_button(), lv_theme_get_color_primary(print_btn.get_button()), LV_STATE_DEFAULT);
  lv_obj_set_style_img_recolor_opa(print_btn.get_button(), LV_OPA_COVER, LV_STATE_DEFAULT);
  lv_obj_set_grid_cell(delete_btn.get_container(), LV_GRID_ALIGN_CENTER, 0, 1, LV_GRID_ALIGN_END, 1, 1);
  delete_btn.disable();
  lv_obj_move_foreground(print_btn.get_container());
  lv_obj_move_foreground(delete_btn.get_container());

#ifndef GUPPY_FF5M
  // prompt
  lv_obj_add_flag(prompt_cont, LV_OBJ_FLAG_HIDDEN);
  lv_obj_set_size(prompt_cont, LV_PCT(100), LV_PCT(100));
  lv_obj_clear_flag(prompt_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_style_bg_opa(prompt_cont, LV_OPA_70, 0);

  lv_obj_set_size(msgbox, LV_PCT(60), LV_PCT(30));
  lv_obj_set_style_border_width(msgbox, 2, 0);
  lv_obj_set_style_bg_color(msgbox, lv_palette_darken(LV_PALETTE_GREY, 1), 0);

  lv_obj_align(msgbox, LV_ALIGN_CENTER, 0, 0);

  lv_obj_add_event_cb(job_btn, &PrintPanel::_handle_btns, LV_EVENT_SHORT_CLICKED, this);
  lv_obj_align(job_btn, LV_ALIGN_BOTTOM_MID, 0, 0);

  lv_obj_add_event_cb(cancel_btn, &PrintPanel::_handle_btns, LV_EVENT_SHORT_CLICKED, this);
  lv_obj_align(cancel_btn, LV_ALIGN_BOTTOM_LEFT, 0, 0);

  lv_obj_add_event_cb(queue_btn, &PrintPanel::_handle_btns, LV_EVENT_SHORT_CLICKED, this);
  lv_obj_align(queue_btn, LV_ALIGN_BOTTOM_RIGHT, 0, 0);

  label = lv_label_create(job_btn);
  lv_label_set_text(label, _("Show task") /* "Показать задание" */);
  lv_obj_center(label);

  label = lv_label_create(cancel_btn);
  lv_label_set_text(label, _("Cancel") /* "Отменить" */);
  lv_obj_center(label);

  label = lv_label_create(queue_btn);
  lv_label_set_text(label, _("Queue") /* "Очередь" */);
  lv_obj_center(label);

  label = lv_label_create(msgbox);
  lv_label_set_text(label, _("Printing...") /* "Печатается..." */);
  lv_obj_align(label, LV_ALIGN_TOP_MID, 0, 0);
#endif

  ws.register_notify_update(this);
}

PrintPanel::~PrintPanel() {
  if (files_cont != NULL) {
    lv_obj_del(files_cont);
    files_cont = NULL;
  }

#ifndef GUPPY_FF5M
  if (prompt_cont != NULL) {
    lv_obj_del(prompt_cont);
    prompt_cont = NULL;
  }
#endif
}

void PrintPanel::consume(json &j) {
  if (j.contains("method") && j["method"] == "notify_filelist_changed") {
    auto action = j["/params/0/action"_json_pointer];
    subscribe();
    return;
  }
  json &pstat_state = j["/params/0/print_stats/state"_json_pointer];
  if (pstat_state.is_null()) {
    return;
  }

  std::lock_guard<std::mutex> lock(lv_lock);
  if(pstat_state.template get<std::string>() != "printing"
     && pstat_state.template get<std::string>() != "paused") {
    print_btn.enable();
  } else {
    print_btn.disable();
  }
}

void PrintPanel::subscribe() {
  ws.send_jsonrpc("server.files.list", R"({"root":"gcodes"})"_json, [this](json &d) {
    const auto files = d.find("result");
    if (files == d.end() || !files->is_array()) {
      spdlog::warn("file list unavailable: {}", d.dump());
      return;
    }

    std::lock_guard<std::mutex> lock(lv_lock);
    std::string cur_path = cur_dir->full_path;
    cur_file = NULL;
    root.clear();

    for (const auto &f : *files) {
      root.add_path(KUtils::split(f.at("path"), '/'), f.at("path"), f.at("modified").template get<uint32_t>());
    }
    cur_dir = root.find_path(KUtils::split(cur_path, '/'));
    show_dir(cur_dir);
  });
}

void PrintPanel::handle_callback(lv_event_t *e) {
  lv_event_code_t code = lv_event_get_code(e);

  if(code == LV_EVENT_VALUE_CHANGED) {
    const char * str_fn = NULL;
    uint16_t row;
    uint16_t col;

    lv_table_get_selected_cell(file_table, &row, &col);
    uint16_t row_count = lv_table_get_row_cnt(file_table);
    if (row == LV_TABLE_CELL_NONE || col == LV_TABLE_CELL_NONE || row >= row_count) {
      return;
    }

    str_fn = lv_table_get_cell_value(file_table, row, col);

    const char *filename = str_fn+5; // +5 skips the LV_SYMBOL and spaces
    if (std::memcmp(LV_SYMBOL_DIRECTORY, str_fn, 3) == 0) {
      if ((strcmp(filename, "..") == 0)) {
        if (cur_dir->parent != cur_dir) {
          cur_dir = cur_dir->parent;
          show_dir(cur_dir);
        }
      } else {
        Tree *dir = cur_dir->get_child(filename);
        if (dir != NULL) {
          cur_dir = dir;
          show_dir(cur_dir);
        }
      }
    }
    else {
      Tree *selected = cur_dir->get_child(filename);
      if (selected != NULL && (cur_file != selected || !metadata_loaded)) {
        cur_file = selected;
        show_file_detail(cur_file);
      }
    }
  }
}

void PrintPanel::show_dir(Tree *dir) {
  delete_btn.disable();
  ++metadata_request_id;
  cur_file = NULL;
  metadata_loaded = false;
  uint32_t index = 0;
  lv_table_set_cell_value_fmt(file_table, index++, 0, LV_SYMBOL_DIRECTORY "  %s", "..");

  bool reversed = reverse_sort;
  std::vector<Tree> sorted_files;
  if (sorted_by == SortByModified) {
    KUtils::sort_map_values<std::string, Tree>(dir->children, sorted_files, [reversed](Tree &x, Tree &y) {
        if (x.is_leaf() && !y.is_leaf()) {
          return false;
        } else if (!x.is_leaf() && y.is_leaf()) {
          return true;
        }

        return reversed ? x.date_modified < y.date_modified : x.date_modified > y.date_modified;
      });
  } else {
    KUtils::sort_map_values<std::string, Tree>(dir->children, sorted_files, [reversed](Tree &x, Tree &y) {
        if (x.is_leaf() && !y.is_leaf()) {
          return false;
        } else if (!x.is_leaf() && y.is_leaf()) {
          return true;
        }

        return reversed ? x.name > y.name : x.name < y.name;
      });
  }

  for (const auto &c : sorted_files) {
    if (c.is_leaf()) {
      lv_table_set_cell_value_fmt(file_table, index, 0, LV_SYMBOL_FILE "  %s", c.name.c_str());
    } else {
      lv_table_set_cell_value_fmt(file_table, index, 0, LV_SYMBOL_DIRECTORY "  %s", c.name.c_str());
    }
    index++;
  }

  lv_table_set_row_cnt(file_table, index);
  lv_obj_scroll_to_y(file_table, 0, LV_ANIM_OFF);

  // XXX: maybe use the directory instead of file endpoint in moonraker
  for (auto &c : sorted_files) {
    if (c.is_leaf()) {
      const auto &selected = dir->children.find(c.name);
      if (selected != dir->children.cend()) {
        cur_file = &selected->second;
        show_file_detail(cur_file);
      }
      break;
    }
  }
  if (cur_file == NULL) {
    json none = {{"result", json::object()}};
    file_panel.refresh_view(none, "");
  }
}

void PrintPanel::show_file_detail(Tree *f) {
  if (!delete_pending) delete_btn.enable();
  const uint32_t request_id = ++metadata_request_id;
  metadata_loaded = false;
  json none = {{"result", json::object()}};
  file_panel.refresh_view(none, f->full_path);
  ws.send_jsonrpc("server.files.metadata", {{"filename", f->full_path}},
                  [path = f->full_path, request_id, this](json &d) { handle_metadata(path, request_id, d); });
}

void PrintPanel::handle_metadata(const std::string &path, uint32_t request_id, json &j) {
  spdlog::trace("handling metadata callback");
  std::lock_guard<std::mutex> lock(lv_lock);
  if (request_id != metadata_request_id || cur_file == NULL || !cur_file->is_leaf() || cur_file->full_path != path) {
    return;
  }
  if (j.contains("result")) {
    metadata_loaded = true;
    file_panel.refresh_view(j, path);
  } else {
    // No metadata (Moonraker: "Metadata not available"): show this file
    // with its details unknown, not the previous file's. A new tap retries.
    spdlog::warn("no metadata for {}: {}", path, j.value("error", json()).dump());
    json none = {{"result", json::object()}};
    file_panel.refresh_view(none, path);
  }
}

void PrintPanel::handle_print_callback(lv_event_t *event) {
  lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_SHORT_CLICKED && cur_file != NULL) {

    json &pstat_state = State::get_instance()
      ->get_data("/printer_state/print_stats/state"_json_pointer);
    spdlog::debug("print panel print stats {}",
                  pstat_state.is_null() ? "nil" : pstat_state.template get<std::string>());

    if (!pstat_state.is_null()
        && pstat_state.template get<std::string>() != "printing"
        && pstat_state.template get<std::string>() != "paused") {
      spdlog::debug("printer ready to print. print file {}", cur_file->full_path);

      // ws.send_jsonrpc("printer.gcode.script",
      //                     json::parse(R"({"script":"PRINT_PREPARE_CLEAR"})"));

      json fname_input = {{"filename", cur_file->full_path }};
      ws.gcode_script("ZCONTROL_ON");
      // Переходим на экран печати после успешного ответа, не ожидая статуса Klipper.
      print_btn.disable();
      ws.send_jsonrpc("printer.print.start", fname_input, [this](json &d) {
        std::lock_guard<std::mutex> lock(lv_lock);
        if (d.contains("error")) {
          spdlog::warn("print start failed: {}", d["error"].dump());
          print_btn.enable();
        } else if (d.contains("result") && Nav::get().active() == Nav::PRINT &&
                   !State::print_pause_active()) {
          print_status.show_status();
        }
      });

    } else {
#ifndef GUPPY_FF5M
      lv_obj_clear_flag(prompt_cont, LV_OBJ_FLAG_HIDDEN);
      lv_obj_move_foreground(prompt_cont);
#else
      print_status.foreground();
#endif
    }
  }
}

void PrintPanel::handle_delete_callback(lv_event_t *event) {
  if (lv_event_get_code(event) != LV_EVENT_SHORT_CLICKED || !cur_file || delete_pending) return;

  const std::string path = cur_file->full_path;
  ButtonContainer::confirm(fmt::format(_("Delete file \"{}\"?"), cur_file->name), [this, path]() {
    if (!cur_file || cur_file->full_path != path || delete_pending) return;

    delete_pending = true;
    delete_btn.disable();
    int sent = ws.send_jsonrpc("server.files.delete_file", {{"path", "gcodes/" + path}},
      [this, path](json &reply) {
        bool ok = reply.contains("result") && !reply.contains("error");
        {
          std::lock_guard<std::mutex> lock(lv_lock);
          delete_pending = false;
          if (ok) {
            file_panel.uncache_thumbnail();
            ++metadata_request_id;
            cur_file = NULL;
            delete_btn.disable();
          } else {
            spdlog::warn("file deletion failed for {}: {}", path, reply.dump());
            if (cur_file && cur_file->full_path == path) delete_btn.enable();
            lv_obj_t *msg = lv_msgbox_create(NULL, NULL, _("Could not delete the file."), NULL, true);
            lv_obj_center(msg);
          }
        }
        if (ok) subscribe();
      });
    if (sent < 0) {
      delete_pending = false;
      delete_btn.enable();
      lv_obj_t *msg = lv_msgbox_create(NULL, NULL, _("Could not delete the file."), NULL, true);
      lv_obj_center(msg);
    }
  });
}

void PrintPanel::handle_btns(lv_event_t *event) {
  lv_event_code_t code = lv_event_get_code(event);
  if (code == LV_EVENT_SHORT_CLICKED) {
    lv_obj_t *btn = lv_event_get_current_target(event);
#ifndef GUPPY_FF5M
    if (cur_file != NULL) {
      spdlog::trace("status prompt clicked");
      if (btn == queue_btn) {
        spdlog::trace("status prompt queue clicked");
      }

      if (btn == job_btn) {
        spdlog::trace("status prompt job clicked");
      }

      if (btn == cancel_btn) {
        spdlog::trace("status prompt cancel clicked");
        lv_obj_move_background(prompt_cont);
        lv_obj_add_flag(prompt_cont, LV_OBJ_FLAG_HIDDEN);
      }
    }
#endif

    if (btn == refresh_btn) {
      subscribe();

    } else if (btn == modified_sort_btn || btn == az_sort_btn) {
      const Sort sort_type = btn == modified_sort_btn ? SortByModified : SortByName;
      reverse_sort = sorted_by == sort_type && !reverse_sort;
      sorted_by = sort_type;
      show_dir(cur_dir);
    }
  }
}
