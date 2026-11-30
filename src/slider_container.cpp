#include "slider_container.h"
#include "spdlog/spdlog.h"

SliderContainer::SliderContainer(lv_obj_t *parent,
                                 const char *label_text,
                                 const void *off_btn_img,
                                 const char *off_text,
                                 const void *max_btn_img,
                                 const char *max_text,
                                 lv_event_cb_t cb,
                                 void *user_data)
  : SliderContainer(parent,
                    label_text,
                    off_btn_img,
                    off_text,
                    cb,
                    user_data,
                    max_btn_img,
                    max_text,
                    cb,
                    user_data,
                    cb,
                    user_data,
                    "%") {
}

SliderContainer::SliderContainer(lv_obj_t *parent,
                                 const char *label_text,
                                 const void *off_btn_img,
                                 const char *off_text,
                                 const void *max_btn_img,
                                 const char *max_text,
                                 lv_event_cb_t cb,
                                 void *user_data,
                                 std::string u)
  : SliderContainer(parent,
                    label_text,
                    off_btn_img,
                    off_text,
                    cb,
                    user_data,
                    max_btn_img,
                    max_text,
                    cb,
                    user_data,
                    cb,
                    user_data,
                    u) {
}


SliderContainer::SliderContainer(lv_obj_t *parent,
                                 const char *label_text,
                                 const void *off_btn_img,
                                 const char *off_text,
                                 lv_event_cb_t off_cb,
                                 void * off_cb_user_data,
                                 const void *max_btn_img,
                                 const char *max_text,
                                 lv_event_cb_t max_cb,
                                 void * max_cb_user_data,
                                 lv_event_cb_t slider_cb,
                                 void * slider_user_data,
                                 std::string u)
  : cont(lv_obj_create(parent))
  , label(lv_label_create(cont))
  , control_cont(lv_obj_create(cont))
  , off_btn(control_cont, off_btn_img, off_text, off_cb, off_cb_user_data)
  , slider_cont(lv_obj_create(control_cont))
  , slider(lv_slider_create(slider_cont))
  , slider_value(lv_label_create(slider_cont))
  , max_btn(control_cont, max_btn_img, max_text, max_cb, max_cb_user_data)
  , unit(u)
{
  delim = 1;
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_flex_flow(cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_style_border_side(cont, LV_BORDER_SIDE_BOTTOM, 0);
  lv_obj_set_style_border_width(cont, 2, 0);
  lv_obj_set_style_pad_all(cont, 0, 0);
  lv_obj_set_style_pad_row(cont, 0, 0);
  lv_obj_set_size(cont, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_align(cont, LV_ALIGN_CENTER, 0, 0);

  lv_label_set_text(label, label_text);
  lv_obj_set_width(label, LV_PCT(100));

  lv_obj_clear_flag(control_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(control_cont, lv_pct(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(control_cont, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(control_cont, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_all(control_cont, 0, 0);
  lv_obj_set_style_pad_bottom(control_cont, 7, 0);

  lv_obj_clear_flag(slider_cont, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(slider_cont, LV_PCT(45), LV_SIZE_CONTENT);
  lv_obj_set_style_pad_all(slider_cont, 0, 0);

  lv_obj_align(slider, LV_ALIGN_CENTER, 0, 0);
  lv_obj_set_size(slider, LV_PCT(85), 20); // Ширина 85%, высота 20px
  lv_obj_align_to(slider_value, slider, LV_ALIGN_OUT_BOTTOM_MID, 0, 30);

  if (max_text == NULL) {
    max_btn.hide();
  }

  if (slider_cb != NULL) {
    lv_obj_add_event_cb(slider, slider_cb, LV_EVENT_RELEASED, slider_user_data);
  }

  lv_obj_add_event_cb(slider, &SliderContainer::_handle_value_update,
                      LV_EVENT_VALUE_CHANGED, this);
}

SliderContainer::~SliderContainer() {
  if (cont != NULL) {
    lv_obj_del(cont);
    cont = NULL;
  }
}

lv_obj_t *SliderContainer::get_container() {
  return cont;
}

lv_obj_t *SliderContainer::get_slider() {
  return slider;
}

lv_obj_t *SliderContainer::get_off() {
  return off_btn.get_container();
}

lv_obj_t *SliderContainer::get_max() {
  return max_btn.get_container();
}

void SliderContainer::compact() {
  lv_obj_add_flag(lv_obj_get_child(off_btn.get_container(), 1), LV_OBJ_FLAG_HIDDEN);
  lv_obj_add_flag(lv_obj_get_child(max_btn.get_container(), 1), LV_OBJ_FLAG_HIDDEN);

  lv_obj_set_flex_align(control_cont, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_bottom(control_cont, 0, 0);
  lv_obj_set_flex_flow(slider_cont, LV_FLEX_FLOW_COLUMN);
  lv_obj_set_flex_align(slider_cont, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_row(slider_cont, 5, 0);
  lv_obj_set_style_pad_bottom(slider_cont, 7, 0);

  lv_obj_t *header = lv_obj_create(slider_cont);
  lv_obj_remove_style_all(header);
  lv_obj_clear_flag(header, LV_OBJ_FLAG_SCROLLABLE);
  lv_obj_set_size(header, LV_PCT(100), LV_SIZE_CONTENT);
  lv_obj_set_flex_flow(header, LV_FLEX_FLOW_ROW);
  lv_obj_set_flex_align(header, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
  lv_obj_set_style_pad_column(header, 6, 0);
  lv_obj_move_to_index(header, 0);

  lv_obj_set_parent(label, header);
  lv_obj_set_width(label, LV_SIZE_CONTENT);
  lv_obj_set_style_max_width(label, LV_PCT(70), 0);
  lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
  lv_obj_set_parent(slider_value, header);
  lv_obj_set_width(slider_value, LV_SIZE_CONTENT);
}

void SliderContainer::set_range(int min_range, int max_range) {
  delim = 1;
  lv_slider_set_range(slider, min_range, max_range);
}

void SliderContainer::set_label(const char *text) {
  lv_label_set_text(label, text);
}

void SliderContainer::set_range_float(int min_range, int max_range) {
  delim = 1000;
  lv_slider_set_range(slider, min_range, max_range);
}

void SliderContainer::update_value(int value) {
  lv_label_set_text(slider_value, fmt::format("{}{}", (float)value/(float)delim, unit).c_str());
  lv_slider_set_value(slider, value, LV_ANIM_ON);
  if (lv_obj_get_parent(slider_value) == slider_cont)
    lv_obj_align_to(slider_value, slider, LV_ALIGN_OUT_BOTTOM_MID, 0, 10);
}

void SliderContainer::handle_value_update(lv_event_t *event) {
  lv_obj_t * obj = lv_event_get_target(event);
  update_value((int)lv_slider_get_value(obj));
}

#ifdef GUPPY_FF5M
void SliderContainer::stack_rows(lv_obj_t *cont) {
  // Four rows of about 116 px in the 480 px content area: no room for the
  // theme's padding; what is left goes between the rows.
  lv_obj_set_style_pad_ver(cont, 0, 0);
  lv_obj_set_style_pad_row(cont, 0, 0);
  // Без отступа под кнопками: шрифт релизной сборки (без патча lvgl 0003)
  // выше, и с ним четыре ряда на 8 px не помещались на экран.
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); i++) {
    lv_obj_set_style_pad_bottom(lv_obj_get_child(lv_obj_get_child(cont, i), -1), 0, 0);
  }
  lv_obj_set_flex_align(cont, LV_FLEX_ALIGN_SPACE_EVENLY, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_START);
  lv_obj_clear_flag(cont, LV_OBJ_FLAG_SCROLLABLE);  // they fit: no scrollbar
  end_rows(cont);
}

void SliderContainer::end_rows(lv_obj_t *cont) {
  // The line under each row separates it from the next; none under the last.
  // Transparent, not removed: the border's inset keeps the row in line.
  lv_obj_t *last = NULL;
  for (uint32_t i = 0; i < lv_obj_get_child_cnt(cont); i++) {
    lv_obj_t *row = lv_obj_get_child(cont, i);
    lv_obj_remove_local_style_prop(row, LV_STYLE_BORDER_OPA, 0);
    if (!lv_obj_has_flag(row, LV_OBJ_FLAG_HIDDEN)) last = row;
  }
  if (last != NULL) lv_obj_set_style_border_opa(last, LV_OPA_TRANSP, 0);
}
#endif
