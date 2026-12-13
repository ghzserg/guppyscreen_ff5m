#include "hv/requests.h"
#include "hv/hurl.h"
#include "config.h"
#include "state.h"
#include "spdlog/spdlog.h"
#include "platform.h"
#include "utils.h"
#include "lvgl/lvgl.h"

#include <cmath>
#include <time.h>
#include <sstream>
#include <iomanip>
#include <sys/ioctl.h>
#include <linux/if.h>
#include <ifaddrs.h>
#include <arpa/inet.h>
#include <unistd.h>
#include <cstring>
#include <experimental/filesystem>
#include <regex>
#include <libintl.h>

#define _(String) gettext(String)

namespace fs = std::experimental::filesystem;

namespace KUtils {

  bool is_homed() {
    auto v = State::get_instance()
      ->get_data("/printer_state/toolhead/homed_axes"_json_pointer);
    if (!v.is_null()) {
      std::string homed_axes = v.template get<std::string>();
      return homed_axes.find("x") != std::string::npos
        && homed_axes.find("y") != std::string::npos
        && homed_axes.find("z") != std::string::npos;
    }
    return false;
  }

  bool is_running_local() {
    Config *conf = Config::get_instance();
    std::string df_host = conf->get<std::string>(conf->df() + "moonraker_host");
    return df_host == "localhost" || df_host == "127.0.0.1";
  }

  std::string get_root_path(const std::string root_name) {
    auto roots = State::get_instance()->get_data("/roots"_json_pointer);
    json filtered;
    std::copy_if(roots.begin(), roots.end(),
                 std::back_inserter(filtered), [&root_name](const json& item) {
                   return item.contains("name") && item["name"] == root_name;
                 });

    spdlog::trace("roots {}, filtered {}", roots.dump(), filtered.dump());
    if (!filtered.empty()) {
      return filtered["/0/path"_json_pointer];
    }

    return "";
  }

  std::pair<std::string, size_t> get_thumbnail(const std::string &gcode_file, json &j, double scale) {
    auto &thumbs = j["/result/thumbnails"_json_pointer];
    if (thumbs.is_array() && !thumbs.empty()) {
      // assume square, look for closest to 300x300
      auto scaled_width = scale * 300;
      spdlog::debug("using thumb at scaled width {}", scaled_width);
      // The closest one with a width and a file path: callers scale the image by
      // dividing by the width. A thumbnail without them (a slicer's or a
      // metadata parser's) doesn't count instead of throwing.
      uint32_t closest_index = 0;
      int thumb_width = 0;
      int closest = 0;
      for (int i = 0; i < thumbs.size(); i++) {
        const json &t = thumbs.at(i);
        if (!t.is_object() || !t.contains("relative_path") || !t["relative_path"].is_string()) {
          continue;
        }
        const std::string &path = t["relative_path"].get_ref<const std::string &>();
        if (path.empty() || path.back() == '/' || path.back() == '\\') {
          continue;  // no file name: it would show the thumbnail directory
        }
        const json &w = t.contains("width") ? t["width"] : json();
        int width = w.is_number() ? w.template get<int>()
          : w.is_string() ? std::atoi(w.template get<std::string>().c_str())
          : 0;
        int cur_diff = std::abs(scaled_width - width);
        if (width > 0 && (thumb_width == 0 || cur_diff < closest)) {
          closest = cur_diff;
          closest_index = i;
          thumb_width = width;
        }
      }
      if (thumb_width <= 0) {
        spdlog::warn("no thumbnail of {} has a width, not showing any", gcode_file);
        return std::make_pair("", 0);
      }

      auto &thumb = thumbs.at(closest_index);
      spdlog::debug("using thumb at index {}, {}", closest_index, thumbs.dump());

      // metadata thumbnail paths are relative to the current gcode file directory
      std::string relative_path = thumb["relative_path"].template get<std::string>();
      size_t found = gcode_file.find_last_of("/\\");
      if (found != std::string::npos) {
        relative_path = gcode_file.substr(0, found + 1) + relative_path;
      }

      Config *conf = Config::get_instance();
      std::string df_host = conf->get<std::string>(conf->df() + "moonraker_host");
      std::string fname = relative_path.substr(relative_path.find_last_of("/\\") + 1);
      std::string fullpath = fmt::format("{}/{}", conf->get<std::string>("/thumbnail_path"), fname);

      // download thumbnail
      if (is_running_local()) {
        spdlog::debug("running locally, skipping thumbnail downloads");
        auto gcode_root = get_root_path("gcodes");
        fullpath = fmt::format("{}/{}", gcode_root, relative_path);
        if (access(fullpath.c_str(), R_OK) != 0) return {"", 0};
      } else {
        std::string thumb_url = fmt::format("http://{}:{}/server/files/gcodes/{}",
                                            df_host,
                                            conf->get<uint32_t>(conf->df() + "moonraker_port"),
                                            HUrl::escape(relative_path));


        // threadpool this
        spdlog::debug("thumb url {}", thumb_url);
        auto size = requests::downloadFile(thumb_url.c_str(), fullpath.c_str());
        spdlog::trace("downloaded size {}", size);
        if (size == 0) return {"", 0};
      }

      return std::make_pair(fullpath, thumb_width);
    }

    return std::make_pair("", 0);
  }

  std::string download_file(const std::string &root,
                            const std::string &fname,
                            const std::string &dest) {

    auto filename = fs::path(fname).filename();
    auto dest_fullpath = fs::path(dest) / filename;

    spdlog::trace("root {}, fname {}, base filename {}, dest_fp {}", root, fname,
                  filename.string(), dest_fullpath.string());
    Config *conf = Config::get_instance();
    std::string df_host = conf->get<std::string>(conf->df() + "moonraker_host");

    std::string file_url = fmt::format("http://{}:{}/server/files/{}/{}",
                                        df_host,
                                        conf->get<uint32_t>(conf->df() + "moonraker_port"),
                                        root,
                                        HUrl::escape(fname));
    // threadpool this
    spdlog::debug("file url {}", file_url);
    auto size = requests::downloadFile(file_url.c_str(), dest_fullpath.c_str());
    spdlog::trace("downloaded file size {}", size);

    return dest_fullpath.string();
  }

  std::vector<std::string> get_interfaces() {
    std::vector<std::string> ifaces;
#ifndef OS_ANDROID
    struct ifaddrs *addrs;
    getifaddrs(&addrs);
    for (struct ifaddrs *addr = addrs; addr != nullptr; addr = addr->ifa_next) {
        if (addr->ifa_addr && addr->ifa_addr->sa_family == AF_PACKET) {
          ifaces.push_back(addr->ifa_name);
        }
    }

    freeifaddrs(addrs);
#endif // OS_ANDROID
    return ifaces;
  }

  std::string interface_ip(const std::string &interface) {
    int fd = socket(AF_INET, SOCK_DGRAM, IPPROTO_IP);
    if (fd < 0) {
      return "";
    }

    struct ifreq ifr{};
    strncpy(ifr.ifr_name, interface.c_str(), IFNAMSIZ - 1);
    int rc = ioctl(fd, SIOCGIFADDR, &ifr);
    close(fd);
    if (rc < 0) {
      return "";
    }

    char ip[INET_ADDRSTRLEN];
    strncpy(ip, inet_ntoa(((sockaddr_in *) &ifr.ifr_addr)->sin_addr), sizeof(ip) - 1);
    ip[sizeof(ip) - 1] = 0;
    return ip;
  }

#ifndef GUPPY_FF5M
  std::string get_wifi_interface() {
    std::string wpa_socket = Config::get_instance()->get<std::string>("/wpa_supplicant");
    if (fs::is_directory(fs::status(wpa_socket))) {
      for (const auto &e : fs::directory_iterator(wpa_socket)) {
        if (fs::is_socket(e.path()) && e.path().string().find("p2p") == std::string::npos) {
          return e.path().filename().string();
        }
      }
    }

    return "";
  }
#endif

  template <typename Out>
  void split(const std::string &s, char delim, Out result) {
    std::istringstream iss(s);
    std::string item;
    while (std::getline(iss, item, delim)) {
        *result++ = item;
    }
  }

  std::vector<std::string> split(const std::string &s, char delim) {
    std::vector<std::string> elems;
    split(s, delim, std::back_inserter(elems));
    return elems;
  }

  std::string get_obj_name(const std::string &id) {
    size_t pos = id.find_last_of(' ');
    return id.substr(pos + 1);
  }

  std::string to_title(std::string s) {
    bool last = true;
    for (char& c : s) {
      c = last ? std::toupper(c) : std::tolower(c);
      if (c == '_') {
        c = ' ';
      }

      last = std::isspace(c);
    }
    return s;
  }

std::string end_time(int64_t seconds_to_add) {
    // Получаем текущее время и добавляем секунды
    std::time_t new_time = std::time(nullptr) + seconds_to_add;

    // Конвертируем в локальное время
    std::tm* local_time = std::localtime(&new_time);

    // Форматируем в HH:MM
    std::stringstream ss;
    ss << std::setfill('0')
       << std::setw(2) << local_time->tm_hour << ":"
       << std::setw(2) << local_time->tm_min;

    return ss.str();
}

  std::string eta_string(int64_t s) {
    time_t seconds (s);
    tm p;
    gmtime_r (&seconds, &p);

    std::ostringstream os;

    if (p.tm_yday > 0)
      os << p.tm_yday << _("d ");

    if (p.tm_hour > 0)
      os << p.tm_hour << _("h ");

    if (p.tm_min > 0)
      os << p.tm_min << _("min ");

    os << p.tm_sec << _("s");

    return os.str();
  }

  size_t bytes_to_mb(size_t s) {
    return s / 1024 / 1024;
  }

  std::map<std::string, std::map<std::string, std::string>> parse_macros(const json &m) {
    std::map<std::string, std::map<std::string, std::string>> macros;

    std::regex param_regex(R"(params\.(\w+)(.*))", std::regex_constants::icase);
    std::regex default_value_regex(R"(\|\s*default\s*\(\s*((["'])(?:\\.|[^\x02])*\2|-?[0-9][^,)]*))",
                                   std::regex_constants::icase);
    for (auto &el : m.items()) {
      std::string key = el.key();
      if (key.rfind("gcode_macro ", 0) == 0) {
        if (el.value().is_object() && el.value().contains("gcode")
            && el.value().at("gcode").is_string()) {
          const auto &gcode = el.value().at("gcode");
          auto macro_split = split(el.key(), ' ');
          if (macro_split.size() > 1 && macro_split[1].rfind("_", 0) != 0) {
            std::string macro_name = macro_split[1];

            const auto &gcode_str = gcode.template get<std::string>();
            auto param_begin =
                std::sregex_iterator(gcode_str.begin(), gcode_str.end(), param_regex);
            auto param_end = std::sregex_iterator();

            std::map<std::string, std::string> macro_params;
            for (std::sregex_iterator i = param_begin; i != param_end; ++i) {
              std::smatch match = *i;
              std::string param_name = match.str(1);
              std::string rest = match.str(2);
              std::smatch matches;
              std::string default_value = "";

              spdlog::trace("macro: {}, param; {}, rest: {}", macro_name, param_name, rest);

              if (std::regex_search(rest, matches, default_value_regex)) {
                default_value = matches.str(1);
              }

              macro_params.insert({param_name, default_value});
            }
            macros.insert({macro_name, macro_params});
          }
        }
      }
    }

    return macros;
  }

  static std::string file_src(lv_obj_t *img) {
    const void *src = lv_img_get_src(img);
    if (src != NULL && lv_img_src_get_type(src) == LV_IMG_SRC_FILE) {
      return (const char *)src;
    }
    return "";
  }

  void set_label_text(lv_obj_t *label, const char *text) {
    if (strcmp(lv_label_get_text(label), text) != 0) lv_label_set_text(label, text);
  }

  void set_img_src(lv_obj_t *img, const void *src) {
    std::string old = file_src(img);
    lv_img_set_src(img, src);
    if (src == NULL) {
      // Без источника LVGL рисует белый прямоугольник «No data».
      ((lv_img_t *)img)->src_type = LV_IMG_SRC_SYMBOL;
    }
    if (!old.empty()) {
      lv_img_cache_invalidate_src(old.c_str());
    }
  }

  void uncache_img(lv_obj_t *img) {
    std::string src = file_src(img);
    if (!src.empty()) {
      lv_img_cache_invalidate_src(src.c_str());
    }
  }
  }  // namespace KUtils

namespace {
void spinner_start_angle(void *obj, int32_t v) { lv_arc_set_start_angle((lv_obj_t *)obj, (uint16_t)v); }
void spinner_end_angle(void *obj, int32_t v) { lv_arc_set_end_angle((lv_obj_t *)obj, (uint16_t)v); }
}  // namespace

// The same two animations as lv_spinner's constructor (lv_spinner.c).
void KUtils::spinner_show(lv_obj_t *spinner, uint32_t time_ms, uint16_t arc_len) {
  lv_anim_del(spinner, NULL);
  lv_anim_t a;
  lv_anim_init(&a);
  lv_anim_set_var(&a, spinner);
  lv_anim_set_exec_cb(&a, spinner_end_angle);
  lv_anim_set_repeat_count(&a, LV_ANIM_REPEAT_INFINITE);
  lv_anim_set_time(&a, time_ms);
  lv_anim_set_values(&a, arc_len, 360 + arc_len);
  lv_anim_start(&a);

  lv_anim_set_path_cb(&a, lv_anim_path_ease_in_out);
  lv_anim_set_values(&a, 0, 360);
  lv_anim_set_exec_cb(&a, spinner_start_angle);
  lv_anim_start(&a);

  lv_obj_clear_flag(spinner, LV_OBJ_FLAG_HIDDEN);
}

void KUtils::spinner_hide(lv_obj_t *spinner) {
  lv_anim_del(spinner, NULL);
  lv_obj_add_flag(spinner, LV_OBJ_FLAG_HIDDEN);
}
