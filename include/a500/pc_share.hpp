#pragma once
// A folder of the PC as the AmigaDOS volume PC:. The program L:pc-handler (guest/pcshare) hands every
// request of AmigaDOS over as it is; all the work is done here.
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace a500 {

class PcShare {
 public:
  using Span = std::function<uint8_t*(uint32_t addr, size_t bytes)>;  // Amiga memory in one piece, or null
  using Copy = std::function<bool(uint32_t addr, uint8_t* data, size_t bytes, bool to_amiga)>;  // other Amiga memory

  static constexpr uint32_t kRegisters = 0x00D8F0D0u;  // + 0: address of the control block, + 4: kMagic
  static constexpr uint32_t kMagic = 0x4E795043u;      // "NyPC"

  // An empty or missing folder turns it off.
  void configure(const std::string& folder, Span span, Copy copy = {});
  bool on() const { return !root_.empty(); }
  void reset();  // closes everything

  // control: packet, a spare 24 bytes for a new lock, a lock to be freed, volume node (BPTR), message port
  void call(uint32_t control);

 private:
  struct Entry {  // behind a lock or a file handle
    std::filesystem::path path;
    bool exclusive = false, listed = false;
    std::unique_ptr<std::FILE, int (*)(std::FILE*)> file{nullptr, std::fclose};
    bool writable = false;
    int64_t pos = 0;
    std::vector<std::filesystem::path> names;  // of a directory that is being read
  };
  struct Result { uint32_t value, error; };

  // Amiga memory to work with: in place, or for memory on cards a copy, which goes back at the end if it was for writing.
  class Window {
   public:
    Window(const PcShare& share, uint32_t addr, size_t bytes, bool write);
    ~Window();
    Window(const Window&) = delete;
    Window& operator=(const Window&) = delete;
    uint8_t* get() const { return p_; }
    void unchanged() { write_ = false; }

   private:
    const PcShare& share_;
    uint32_t addr_;
    bool write_;
    uint8_t* p_;
    std::vector<uint8_t> copy_;
  };

  uint32_t long_at(uint32_t addr) const;
  void put_long(uint32_t addr, uint32_t v) const;
  std::string name_at(uint32_t bptr) const;  // a BCPL string
  const std::filesystem::path* dir_of(uint32_t lock) const;
  Entry* of_lock(uint32_t lock);
  Entry* of_file(uint32_t id);
  uint32_t find(uint32_t lock, const std::string& name, std::filesystem::path& out, bool to_create) const;  // 0, or the error
  bool busy(const std::filesystem::path& p, bool exclusive) const;
  Result lock_new(const std::filesystem::path& p, bool exclusive);
  Result open(uint32_t type, uint32_t handle, uint32_t lock, const std::string& name);
  Result describe(const std::filesystem::path& p, uint32_t fib, uint32_t key) const;
  Result next(Entry& e, uint32_t fib);
  Result info(uint32_t addr) const;
  Result act(uint32_t packet);

  std::filesystem::path root_;
  Span span_;
  Copy copy_;
  std::map<uint32_t, Entry> entries_;
  uint32_t next_id_ = 1, control_ = 0;
};

}  // namespace a500
