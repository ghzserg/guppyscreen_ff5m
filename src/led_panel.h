#ifndef __LED_PANEL_H__
#define __LED_PANEL_H__

#include "lvgl/lvgl.h"
#include "websocket_client.h"
#include "notify_consumer.h"
#include "slider_container.h"
#include "button_container.h"

#include <mutex>
#include <map>
#ifdef GUPPY_FF5M
#include <optional>
#endif

class LedPanel : public NotifyConsumer {
 public:
  LedPanel(KWebSocketClient &, std::mutex &);
  ~LedPanel();

  void consume(json &j);

  lv_obj_t *get_container();
  void init(json&);
  void foreground();
#if defined(GUPPY_FF5M) && !defined(ZBOLT)
  void update_icon(ButtonContainer &button, const json &status, bool initial = false);
#endif
#ifdef GUPPY_FF5M
  bool quick_available() const;
  static int quick_brightness();
  bool quick_toggle();
  void save_quick_brightness(int brightness);
#endif
  void handle_led_update(lv_event_t *event);
  void handle_led_update_generic(lv_event_t *event);


  static void _handle_led_update(lv_event_t *event) {
    LedPanel *panel = (LedPanel*)event->user_data;
    panel->handle_led_update(event);
  };

  static void _handle_led_update_generic(lv_event_t *event) {
    LedPanel *panel = (LedPanel*)event->user_data;
    panel->handle_led_update_generic(event);
  };


 private:
#ifdef GUPPY_FF5M
  std::optional<double> quick_value() const;
  std::string brightness_command(int brightness) const;
#endif
  KWebSocketClient &ws;
  lv_obj_t *ledpanel_cont;
  lv_obj_t *leds_cont;
  std::map<std::string, std::shared_ptr<SliderContainer>> leds;

};

#endif // __LED_PANEL_H__
