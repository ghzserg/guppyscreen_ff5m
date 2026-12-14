#include "sysinfo_panel.h"
#include "nav.h"
#include "state.h"
#include "utils.h"
#include "config.h"
#include "theme.h"
#include "spdlog/spdlog.h"
#ifdef GUPPY_FF5M
#include "lv_drivers/display/fbdev.h"
#endif
#include "guppyscreen.h"
#ifdef GUPPY_FF5M
#include "sensor_container.h"
#include "led_panel.h"
#endif

#include <algorithm>
#include <iterator>
#include <map>


#ifdef GUPPYSCREEN_VERSION
#define GS_VERSION GUPPYSCREEN_VERSION
#else
#define GS_VERSION "dev-snapshot"
#endif

std::vector<std::string> SysInfoPanel::log_levels = {
  "trace",
  "debug",
  "info"
};

static std::map<int32_t, uint32_t> sleepsec_to_dd_idx = {
  {-1, 0}, // never
  {300, 1}, // 5 min
  {600, 2}, // 10 min
  {1200, 3}, // 20 min
  {1800, 4}, // 30 min
  {3600, 5}, // 1 hour
  {18000, 6} // 5 hour
};

static std::map<std::string, int32_t> sleep_label_to_sec = {
  {"None", -1}, // never
  {"5m", 300}, // 5 min
  {"10m", 600}, // 10 min
  {"20m", 1200}, // 20 min
  {"30m", 1800}, // 30 min
  {"1h", 3600}, // 1 hour
  {"5h", 18000} // 5 hour
};

SysInfoPanel::SysInfoPanel(KWebSocketClient &c
#ifdef GUPPY_FF5M
                            , LedPanel &led_panel
                            , std::function<void(bool)> clock_changed_cb
                            , std::function<void()> filament_colors_changed_cb
                            , std::function<void()> chart_max_changed_cb
#endif
                            )
  : ws(c)
  , cont(lv_obj_create(Nav::get().content()))
  , left_cont(lv_obj_create(cont))
  , right_cont(lv_obj_create(cont))
  , network_label(lv_label_create(right_cont))
    // display sleep
  , disp_sleep_cont(lv_obj_create(left_cont))
  , display_sleep_dd(lv_dropdown_create(disp_sleep_cont))
#ifdef GUPPY_FF5M
  , disp_brightness_cont(lv_obj_create(left_cont))
  , disp_brightness_dd(lv_dropdown_create(disp_brightness_cont))
  , led_panel(led_panel)
  , quick_led_cont(lv_obj_create(right_cont))
  , quick_led_toggle(lv_switch_create(quick_led_cont))
  , led_brightness_cont(lv_obj_create(right_cont))
  , led_brightness_dd(lv_dropdown_create(led_brightness_cont))
#endif

    // log level
  , ll_cont(lv_obj_create(left_cont))
  , loglevel_dd(lv_dropdown_create(ll_cont))
  , loglevel(1)

    // estop prompt
  , estop_toggle_cont(lv_obj_create(left_cont))
  , prompt_estop_toggle(lv_switch_create(estop_toggle_cont))
  , exclude_toggle_cont(lv_obj_create(left_cont))
  , prompt_exclude_toggle(lv_switch_create(exclude_toggle_cont))
#ifdef GUPPY_FF5M
  , clock_toggle_cont(lv_obj_create(left_cont))
  , clock_toggle(lv_switch_create(clock_toggle_cont))
  , clock_changed(std::move(clock_changed_cb))
  , filament_colors_cont(lv_obj_create(left_cont))
  , filament_colors_toggle(lv_switch_create(filament_colors_cont))
  , filament_colors_changed(std::move(filament_colors_changed_cb))
  , chart_max_cont(lv_obj_create(left_cont))
  , chart_max_dd(lv_dropdown_create(chart_max_cont))
  , chart_max_changed(std::move(chart_max_changed_cb))
#endif

#ifndef GUPPY_FF5M
    // Z axis icons
  , z_icon_toggle_cont(lv_obj_create(left_cont))
  , z_icon_toggle(lv_switch_create(z_icon_toggle_cont))
#endif
  , theme_cont(lv_obj_create(right_cont))
  , theme_dd(lv_dropdown_create(theme_cont))
  , theme(0)

{
  lv_obj_move_background(cont);
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(cont, LV_PCT(100), LV_PCT(100));
  lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_ROW);

  lv_obj_clear_flag(left_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(left_cont, LV_PCT(60), LV_PCT(100));
  lv_obj_set_flex_flow(left_cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(left_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  lv_obj_set_scroll_dir(right_cont, LV_DIR_VER);
  lv_obj_set_size(right_cont, LV_PCT(40), LV_PCT(100));
  lv_obj_set_flex_flow(right_cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(right_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);

  Config *conf = Config::get_instance();
  lv_obj_t *l = lv_label_create(disp_sleep_cont);
  lv_obj_set_size(disp_sleep_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(disp_sleep_cont, 0, 0);
  lv_label_set_text(l, _("Screen off") /* "Отключение экрана" */);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(display_sleep_dd, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_dropdown_set_options(display_sleep_dd,
                          "None\n"
                          "5m\n"
                          "10m\n"
                          "20m\n"
                          "30m\n"
                          "1h\n"
                          "5h");


  auto v = conf->get_json("/display_sleep_sec");
  if (!v.is_null()) {
    auto sleep_sec = v.template get<int32_t>();
    const auto &el = sleepsec_to_dd_idx.find(sleep_sec);
    if (el != sleepsec_to_dd_idx.end()) {
      lv_dropdown_set_selected(display_sleep_dd, el->second);
    }
  }
  lv_obj_add_event_cb(display_sleep_dd, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

#ifdef GUPPY_FF5M
  lv_obj_t *l2 = lv_label_create(disp_brightness_cont);
  lv_obj_set_size(disp_brightness_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(disp_brightness_cont, 0, 0);
  lv_label_set_text(l2, _("Brightness") /* "Яркость дисплея" */);
  lv_obj_align(l2, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(disp_brightness_dd, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_dropdown_set_options(disp_brightness_dd,
                          "10\n"
                          "20\n"
                          "30\n"
                          "40\n"
                          "50\n"
                          "60\n"
                          "70\n"
                          "80\n"
                          "90\n"
                          "100");

  auto v2 = conf->get_json("/display_brightness");
  if (!v2.is_null()) {
    auto bn = v2.template get<int32_t>();
    lv_dropdown_set_selected(disp_brightness_dd, (bn/10)-1);
  }
  lv_obj_add_event_cb(disp_brightness_dd, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);
#endif

  lv_obj_set_size(ll_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(ll_cont, 0, 0);
  l = lv_label_create(ll_cont);
  lv_label_set_text(l, _("Log level") /* "Уровень логирования" */);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(loglevel_dd, LV_ALIGN_RIGHT_MID, 0, 0);

  lv_dropdown_set_options(loglevel_dd, fmt::format("{}", fmt::join(log_levels, "\n")).c_str());

  auto df = conf->get_json("/default_printer");
  json j_null;
  v = !df.empty() ? conf->get_json(conf->df() + "log_level") : j_null;
  if (!v.is_null()) {
    auto it = std::find(log_levels.begin(), log_levels.end(), v.template get<std::string>());
    if (it != std::end(log_levels)) {
      loglevel = std::distance(log_levels.begin(), it);
      lv_dropdown_set_selected(loglevel_dd, loglevel);
    }
  } else {
    lv_dropdown_set_selected(loglevel_dd, loglevel);
  }

  lv_obj_add_event_cb(loglevel_dd, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

  lv_obj_set_size(estop_toggle_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(estop_toggle_cont, 0, 0);

  l = lv_label_create(estop_toggle_cont);
  lv_label_set_text(l, _("Emergency stop confirmation") /* "Подтверждение аварийной остановки" */);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(prompt_estop_toggle, LV_ALIGN_RIGHT_MID, 0, 0);

  v = conf->get_json("/prompt_emergency_stop");
  if (!v.is_null()) {
    if (v.template get<bool>()) {
      lv_obj_add_state(prompt_estop_toggle, LV_STATE_CHECKED);
    } else {
      lv_obj_clear_state(prompt_estop_toggle, LV_STATE_CHECKED);
    }
  } else {
    lv_obj_add_state(prompt_estop_toggle, LV_STATE_CHECKED);
  }

  lv_obj_add_event_cb(prompt_estop_toggle, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

  lv_obj_set_size(exclude_toggle_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(exclude_toggle_cont, 0, 0);
  l = lv_label_create(exclude_toggle_cont);
  lv_label_set_text(l, _("Object exclusion confirmation"));
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(prompt_exclude_toggle, LV_ALIGN_RIGHT_MID, 0, 0);
  if (conf->get<bool>("/prompt_exclude_object"))
    lv_obj_add_state(prompt_exclude_toggle, LV_STATE_CHECKED);
  lv_obj_add_event_cb(prompt_exclude_toggle, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

#ifdef GUPPY_FF5M
  lv_obj_set_size(clock_toggle_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(clock_toggle_cont, 0, 0);
  l = lv_label_create(clock_toggle_cont);
  lv_label_set_text(l, _("Clock") /* "Часы" */);
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(clock_toggle, LV_ALIGN_RIGHT_MID, 0, 0);
  if (conf->get<bool>("/show_clock")) lv_obj_add_state(clock_toggle, LV_STATE_CHECKED);
  lv_obj_add_event_cb(clock_toggle, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

  lv_obj_set_size(filament_colors_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(filament_colors_cont, 0, 0);
  l = lv_label_create(filament_colors_cont);
  lv_label_set_text(l, _("Filament colors"));
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(filament_colors_toggle, LV_ALIGN_RIGHT_MID, 0, 0);
  if (conf->get<bool>("/use_filament_colors")) lv_obj_add_state(filament_colors_toggle, LV_STATE_CHECKED);
  lv_obj_add_event_cb(filament_colors_toggle, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);
  lv_obj_add_flag(filament_colors_cont, LV_OBJ_FLAG_HIDDEN);

  lv_obj_set_size(chart_max_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(chart_max_cont, 0, 0);
  l = lv_label_create(chart_max_cont);
  lv_label_set_text(l, _("Max graph temperature"));
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(chart_max_dd, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_dropdown_set_options(chart_max_dd, fmt::format("{}", fmt::join(SensorContainer::chart_max_options(), "\n")).c_str());
  show_chart_max();
  lv_obj_add_event_cb(chart_max_dd, &SysInfoPanel::_handle_callback, LV_EVENT_VALUE_CHANGED, this);
  lv_obj_move_to_index(chart_max_cont, lv_obj_get_index(ll_cont) + 1);  // строкой под «Log level»
#endif

#ifndef GUPPY_FF5M
    /* Z icon selection */
  lv_obj_set_size(z_icon_toggle_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(z_icon_toggle_cont, 0, 0);

  l = lv_label_create(z_icon_toggle_cont);
  lv_label_set_text(l, "Invert Z Icon");
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(z_icon_toggle, LV_ALIGN_RIGHT_MID, 0, 0);

  v = conf->get_json("/invert_z_icon");
  if (!v.is_null()) {
    if (v.template get<bool>()) {
      lv_obj_add_state(z_icon_toggle, LV_STATE_CHECKED);
    } else {
      lv_obj_clear_state(z_icon_toggle, LV_STATE_CHECKED);
    }
  } else {
    // Default is cleared
    lv_obj_clear_state(z_icon_toggle, LV_STATE_CHECKED);
  }

  lv_obj_add_event_cb(z_icon_toggle, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

#endif

  lv_obj_move_to_index(theme_cont, 0);
  lv_obj_set_size(theme_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(theme_cont, 0, 0);
  lv_obj_set_flex_flow(theme_cont, LV_FLEX_FLOW_COLUMN);
  l = lv_label_create(theme_cont);
  lv_label_set_text(l, _("Theme"));
  lv_obj_move_to_index(l, 0);
  lv_obj_set_width(theme_dd, LV_PCT(100));
  lv_dropdown_set_options(theme_dd, fmt::format("{}\n{}\n{}\n{}\n{}\n{}",
      _("Blue"), _("Red"), _("Green"), _("Purple"), _("Pink"), _("Yellow")).c_str());
  theme = Theme::index(conf->get_json("/theme"));
  lv_dropdown_set_selected(theme_dd, theme);
  lv_obj_add_event_cb(theme_dd, &SysInfoPanel::_handle_callback,
                      LV_EVENT_VALUE_CHANGED, this);

#ifdef GUPPY_FF5M
  lv_obj_move_to_index(quick_led_cont, 1);
  lv_obj_set_size(quick_led_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(quick_led_cont, 0, 0);
  l = lv_label_create(quick_led_cont);
  lv_label_set_text(l, _("Quick LED control"));
  lv_obj_set_width(l, lv_pct(58));
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_align(quick_led_toggle, LV_ALIGN_RIGHT_MID, 0, 0);
  if (conf->get<bool>("/quick_led_control"))
    lv_obj_add_state(quick_led_toggle, LV_STATE_CHECKED);
  lv_obj_add_event_cb(quick_led_toggle, &SysInfoPanel::_handle_callback, LV_EVENT_VALUE_CHANGED, this);

  lv_obj_move_to_index(led_brightness_cont, 2);
  lv_obj_set_size(led_brightness_cont, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(led_brightness_cont, 0, 0);
  l = lv_label_create(led_brightness_cont);
  lv_label_set_text(l, _("LED brightness"));
  lv_obj_set_width(l, lv_pct(54));
  lv_obj_align(l, LV_ALIGN_LEFT_MID, 0, 0);
  lv_obj_set_width(led_brightness_dd, lv_pct(44));
  lv_obj_align(led_brightness_dd, LV_ALIGN_RIGHT_MID, 0, 0);
  lv_obj_add_event_cb(led_brightness_dd, &SysInfoPanel::_handle_callback, LV_EVENT_VALUE_CHANGED, this);
  lv_obj_add_flag(quick_led_cont, LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(led_brightness_cont, LV_OBJ_FLAG_HIDDEN);
#endif

}

SysInfoPanel::~SysInfoPanel() {
  if (cont != NULL) {
    lv_obj_del(cont);
    cont = NULL;
  }
}

void SysInfoPanel::foreground() {
  lv_obj_move_foreground(cont);
#ifdef GUPPY_FF5M
  if (State::get_instance()->get_extruders().size() > 1)
    lv_obj_clear_flag(filament_colors_cont, LV_OBJ_FLAG_HIDDEN);
  else
    lv_obj_add_flag(filament_colors_cont, LV_OBJ_FLAG_HIDDEN);
  show_chart_max();  // по умолчанию зависит от числа экструдеров, известного после подключения
  shown_led_brightness = -1;
  show_quick_led();
#endif

  auto ifaces = KUtils::get_interfaces();
  std::vector<std::string> network_detail;
  network_detail.push_back(_("Network") /* "Сеть" */);
  for (auto &iface : ifaces) {
    auto ip = KUtils::interface_ip(iface);
    network_detail.push_back(fmt::format("\t{}: {}", iface, ip));
  }
  lv_label_set_text(network_label, fmt::format("{}\n\nGuppyScreen\n\tVersion: " GS_VERSION,
                                               fmt::join(network_detail, "\n")).c_str());
}

#ifdef GUPPY_FF5M
void SysInfoPanel::show_quick_led() {
  if (!led_panel.quick_available()) {
    lv_obj_add_flag(quick_led_cont, LV_OBJ_FLAG_HIDDEN);
    lv_obj_add_flag(led_brightness_cont, LV_OBJ_FLAG_HIDDEN);
    return;
  }
  lv_obj_clear_flag(quick_led_cont, LV_OBJ_FLAG_HIDDEN);
  if (Config::get_instance()->get<bool>("/quick_led_control")) {
    lv_obj_clear_flag(led_brightness_cont, LV_OBJ_FLAG_HIDDEN);
    refresh_led_brightness();
  } else {
    lv_obj_add_flag(led_brightness_cont, LV_OBJ_FLAG_HIDDEN);
  }
}

void SysInfoPanel::refresh_led_brightness() {
  if (lv_obj_has_flag(led_brightness_cont, LV_OBJ_FLAG_HIDDEN))
    return;
  const int brightness = LedPanel::quick_brightness();
  if (brightness == shown_led_brightness)
    return;
  shown_led_brightness = brightness;
  std::string options;
  uint16_t selected = 0, index = 0;
  // Не округляем значение, заданное через Z-Mod (например, 25% или 0%).
  for (int i = 0; i <= 100; ++i) {
    if (i != brightness && (i == 0 || i % 10 != 0)) continue;
    if (!options.empty()) options += '\n';
    options += fmt::format("{}%", i);
    if (i == brightness) selected = index;
    ++index;
  }
  lv_dropdown_set_options(led_brightness_dd, options.c_str());
  lv_dropdown_set_selected(led_brightness_dd, selected);
}

void SysInfoPanel::show_chart_max() {
  const auto &options = SensorContainer::chart_max_options();
  // chart_max_temp всегда один из вариантов.
  const auto it = std::find(options.begin(), options.end(), SensorContainer::chart_max_temp());
  lv_dropdown_set_selected(chart_max_dd, std::distance(options.begin(), it));
}
#endif

void SysInfoPanel::handle_callback(lv_event_t *e)
{
  if (lv_event_get_code(e) == LV_EVENT_SHORT_CLICKED) {
  }
  else if (lv_event_get_code(e) == LV_EVENT_VALUE_CHANGED) {
    lv_obj_t *obj = lv_event_get_target(e);
    Config *conf = Config::get_instance();
    if (obj == loglevel_dd) {
      auto idx = lv_dropdown_get_selected(loglevel_dd);
      if (idx != loglevel) {
        if (loglevel < log_levels.size()) {
          loglevel = idx;
          auto ll = spdlog::level::from_str(log_levels[loglevel]);

          spdlog::set_level(ll);
          spdlog::flush_on(ll);
          spdlog::debug("setting log_level to {}", log_levels[loglevel]);
          conf->set<std::string>(conf->df() + "log_level", log_levels[loglevel]);
          conf->save();
        }
      }
    }
    else if (obj == prompt_estop_toggle) {
      bool should_prompt = lv_obj_has_state(prompt_estop_toggle, LV_STATE_CHECKED);
      conf->set<bool>("/prompt_emergency_stop", should_prompt);
      conf->save();
    }
    else if (obj == prompt_exclude_toggle) {
      conf->set<bool>("/prompt_exclude_object", lv_obj_has_state(prompt_exclude_toggle, LV_STATE_CHECKED));
      conf->save();
    }
#ifdef GUPPY_FF5M
    else if (obj == clock_toggle) {
      const bool enabled = lv_obj_has_state(clock_toggle, LV_STATE_CHECKED);
      conf->set<bool>("/show_clock", enabled);
      conf->save();
      clock_changed(enabled);
    } else if (obj == filament_colors_toggle) {
      conf->set<bool>("/use_filament_colors", lv_obj_has_state(filament_colors_toggle, LV_STATE_CHECKED));
      conf->save();
      filament_colors_changed();
    } else if (obj == quick_led_toggle) {
      conf->set<bool>("/quick_led_control", lv_obj_has_state(quick_led_toggle, LV_STATE_CHECKED));
      conf->save();
      shown_led_brightness = -1;
      show_quick_led();
    } else if (obj == led_brightness_dd) {
      char buf[5];
      lv_dropdown_get_selected_str(led_brightness_dd, buf, sizeof(buf));
      led_panel.save_quick_brightness(atoi(buf));
      shown_led_brightness = -1;
    } else if (obj == chart_max_dd) {
      // Варианты списка — chart_max_options по порядку.
      conf->set<int32_t>("/chart_max_temp", SensorContainer::chart_max_options()[lv_dropdown_get_selected(chart_max_dd)]);
      conf->save();
      chart_max_changed();
    }
#endif
    else if (obj == display_sleep_dd) {
      char buf[64];
      lv_dropdown_get_selected_str(display_sleep_dd, buf, sizeof(buf));
      std::string sleep_label = std::string(buf);
      const auto &el = sleep_label_to_sec.find(sleep_label);
      if (el != sleep_label_to_sec.end())
      {
        conf->set<int32_t>("/display_sleep_sec", el->second);
        conf->save();
        GuppyScreen::get()->set_display_sleep(el->second);
      }
#ifndef GUPPY_FF5M
    }
    else if (obj == z_icon_toggle) {
      bool inverted = lv_obj_has_state(z_icon_toggle, LV_STATE_CHECKED);
      conf->set<bool>("/invert_z_icon", inverted);
      conf->save();
#endif
    } else if (obj == theme_dd) {
      const auto idx = lv_dropdown_get_selected(theme_dd);
      if (idx < Theme::colors.size() && idx != theme) {
        theme = idx;
        conf->set<std::string>("/theme", Theme::colors[theme].name);
        conf->save();
        GuppyScreen::refresh_theme(lv_color_hex(Theme::colors[theme].primary));
      }
#ifdef GUPPY_FF5M
    } else if (obj == disp_brightness_dd) {
        char buf[5]; // max 100
        lv_dropdown_get_selected_str(disp_brightness_dd, buf, sizeof(buf));
        int bn = atoi(buf);
        conf->set<int32_t>("/display_brightness", bn);
        conf->save();
        fbdev_brightness(bn);
#endif
    }
  }
}
