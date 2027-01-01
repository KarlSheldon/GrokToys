#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace a500 {

// Raspberry Pi 3A+ Direct HDMI Console & Setup Environment (PiStorm Expansion).
// Separate from VideoCore IV RTG mode: renders a live 800x600 RPi 3A+ HDMI display
// with interactive keyboard & mouse support, real microSD card image attach/eject,
// FAT16/FAT32 boot partition inspection & config.txt/cmdline.txt editing, and RPi reboot.
class RpiDirectConsole {
 public:
  static constexpr int kWidth = 800;
  static constexpr int kHeight = 600;

  enum class Tab : int {
    Settings = 0,
    Terminal = 1,
    ConfigTxt = 2,
  };

  // Action returned by mouse/key interaction when the host frontend should perform a UI action.
  enum class HostAction : int {
    None = 0,
    RequestAttachSd = 1,
    SwitchToRtg = 2,
  };

  struct SdFileEntry {
    std::string name;
    uint32_t size = 0;
    uint32_t first_cluster = 0;
    uint32_t dir_entry_off = 0;
  };

  struct SettingItem {
    std::string key;
    std::string label;
    std::string value;
    std::vector<std::string> choices;
  };

  RpiDirectConsole();

  void reset(const std::string& sd_path = "");
  bool attach_sd(const std::string& path);
  void eject_sd();
  void reboot();
  bool save_config_to_sd();

  bool sd_inserted() const { return sd_inserted_; }
  const std::string& sd_path() const { return sd_path_; }
  uint64_t sd_size_bytes() const { return sd_size_bytes_; }
  int boot_count() const { return boot_count_; }
  Tab active_tab() const { return tab_; }
  void set_active_tab(Tab t) { tab_ = t; dirty_ = true; }
  const std::string& config_txt() const { return config_txt_; }
  const std::string& cmdline_txt() const { return cmdline_txt_; }
  const std::vector<SdFileEntry>& boot_files() const { return boot_files_; }

  // Keyboard & Mouse input from host when RPi 3 Direct display is active
  HostAction on_mouse_move(int x, int y);
  HostAction on_mouse_click(int x, int y, bool left = true);
  HostAction on_key_down(int vk_code);
  HostAction on_char(char ch);

  void tick_frame();
  const uint32_t* framebuffer() const;

 private:
  void init_default_settings();
  void parse_sd_image();
  void sync_settings_from_config_txt();
  std::string build_config_txt_from_settings() const;
  void exec_terminal_command(const std::string& cmd);
  void log_line(const std::string& line);
  void render() const;

  bool sd_inserted_ = false;
  std::string sd_path_;
  uint64_t sd_size_bytes_ = 0;
  uint32_t fat_part_lba_ = 0;
  uint32_t fat_part_sectors_ = 0;
  uint32_t rdb_part_lba_ = 0;
  uint32_t rdb_part_sectors_ = 0;
  uint16_t fat_bytes_per_sec_ = 512;
  uint8_t fat_sec_per_clus_ = 1;
  uint16_t fat_reserved_sec_ = 1;
  uint8_t fat_num_fats_ = 2;
  uint16_t fat_root_entries_ = 512;
  uint32_t fat_sectors_per_fat_ = 0;
  uint32_t fat_data_lba_ = 0;
  uint32_t fat_root_lba_ = 0;
  bool fat_is_fat32_ = false;
  uint32_t fat32_root_cluster_ = 2;

  std::vector<SdFileEntry> boot_files_;
  std::string config_txt_;
  std::string cmdline_txt_;
  std::vector<SettingItem> settings_;
  int selected_setting_ = 0;
  int config_scroll_ = 0;
  std::vector<std::string> term_lines_;
  std::string term_input_;
  std::string status_banner_;

  Tab tab_ = Tab::Settings;
  int boot_count_ = 0;
  int boot_anim_frames_ = 0;
  int cursor_x_ = 400;
  int cursor_y_ = 300;
  bool cursor_visible_ = true;
  int blink_frames_ = 0;

  mutable bool dirty_ = true;
  mutable std::vector<uint32_t> fb_;
};

}  // namespace a500
