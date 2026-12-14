#ifndef __SYSINFO_PANEL_H__
#define __SYSINFO_PANEL_H__

#include "button_container.h"
#include "lvgl/lvgl.h"

#include <functional>
#include <vector>
#include <string>
#include "websocket_client.h"
#ifdef GUPPY_FF5M
class LedPanel;
#endif

class SysInfoPanel {
 public:
  SysInfoPanel(KWebSocketClient &c
#ifdef GUPPY_FF5M
               , LedPanel &led_panel
               , std::function<void(bool)> clock_changed
               , std::function<void()> filament_colors_changed
               , std::function<void()> chart_max_changed_cb
#endif
               );
  ~SysInfoPanel();

  void foreground();
#ifdef GUPPY_FF5M
  void refresh_led_brightness();
#endif
  void handle_callback(lv_event_t *event);

  static void _handle_callback(lv_event_t *event) {
    SysInfoPanel *panel = (SysInfoPanel*)event->user_data;
    panel->handle_callback(event);
  };

 private:
  KWebSocketClient &ws;
  lv_obj_t *cont;
  lv_obj_t *left_cont;
  lv_obj_t *right_cont;
  lv_obj_t *network_label;

  lv_obj_t *disp_sleep_cont;
  lv_obj_t *display_sleep_dd;
#ifdef GUPPY_FF5M
  lv_obj_t *disp_brightness_cont;
  lv_obj_t *disp_brightness_dd;
  LedPanel &led_panel;
  lv_obj_t *quick_led_cont;
  lv_obj_t *quick_led_toggle;
  lv_obj_t *led_brightness_cont;
  lv_obj_t *led_brightness_dd;
  int shown_led_brightness = -1;
  void show_quick_led();
#endif

  lv_obj_t *ll_cont;
  lv_obj_t *loglevel_dd;
  uint32_t loglevel;

  lv_obj_t *estop_toggle_cont;
  lv_obj_t *prompt_estop_toggle;
  lv_obj_t *exclude_toggle_cont;
  lv_obj_t *prompt_exclude_toggle;
#ifdef GUPPY_FF5M
  lv_obj_t *clock_toggle_cont;
  lv_obj_t *clock_toggle;
  std::function<void(bool)> clock_changed;
  lv_obj_t *filament_colors_cont;
  lv_obj_t *filament_colors_toggle;
  std::function<void()> filament_colors_changed;
  // Верх шкалы графика Home (SensorContainer::chart_max_temp).
  lv_obj_t *chart_max_cont;
  lv_obj_t *chart_max_dd;
  std::function<void()> chart_max_changed;
  void show_chart_max();  // выбрать в списке текущее значение
#endif

#ifndef GUPPY_FF5M
  lv_obj_t *z_icon_toggle_cont;
  lv_obj_t *z_icon_toggle;
#endif

  lv_obj_t *theme_cont;
  lv_obj_t *theme_dd;
  uint32_t theme;

  static std::vector<std::string> log_levels;
};

#endif //__SYSINFO_PANEL_H__
