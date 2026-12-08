#ifndef __SPOOLMAN_PANEL_H__
#define __SPOOLMAN_PANEL_H__

#include "websocket_client.h"
#include "notify_consumer.h"
#include "button_container.h"
#include "numpad.h"
#include "lvgl/lvgl.h"

#include <map>
#include <mutex>
#include <memory>

class SpoolmanPanel {
 public:
  SpoolmanPanel(KWebSocketClient &c, std::mutex &l);
  ~SpoolmanPanel();

  void init();
  void foreground();
  void refresh_lanes();
  void populate_spools(std::vector<json> &sorted_spools);
  void handle_active_id_update(json &j);

  void handle_callback(lv_event_t *event);
  void handle_spoolman_action(lv_event_t *event);

  static void _handle_callback(lv_event_t *event) {
    SpoolmanPanel *panel = (SpoolmanPanel*)event->user_data;
    panel->handle_callback(event);
  };

  static void _handle_spoolman_action(lv_event_t *event) {
    SpoolmanPanel *panel = (SpoolmanPanel*)event->user_data;
    panel->handle_spoolman_action(event);
  };

 private:
  KWebSocketClient &ws;
  std::mutex &lv_lock;
  lv_obj_t *cont;
  lv_obj_t *spool_table;
  lv_obj_t *controls;
  lv_obj_t *show_archived;
  lv_obj_t *reload_btn;
  int32_t active_id;
  std::map<uint32_t, json> spools;
  uint32_t sorted_by;
  bool opened = false;
  bool afc_mode = false;
  bool lanes_ready = false;
  json lane_names;
  lv_obj_t *lane_controls = nullptr;
  lv_obj_t *lane_select = nullptr;
  lv_obj_t *id_btn = nullptr;
  lv_obj_t *clear_btn = nullptr;
  std::unique_ptr<Numpad> numpad;
  std::vector<std::pair<std::string, int>> lanes;
  std::string lane_options;
  void redraw_spools();
  void query_lanes();
  void assign_spool(std::string lane, int id);
  bool can_assign(const std::string &lane, int id);
};

#endif // __SPOOLMAN_PANEL_H__
