#pragma once

#include <cstddef>
#include <cstdint>
#include <memory>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace a500 {

class M68k;
class Bus;

// Translates the code of a 68020 to 68060 into code of the PC (x86-64), a piece up to the next branch at a time.
//
// The translated code only touches plain memory (Bus::plain_page). An instruction that would reach
// the chips, a register of a card or anything else that is not memory is left for the interpreter,
// which does it at the right moment with all its effects. So hardware behaves as before, and only
// what lies between the accesses to it becomes faster. docs/M68K-JIT.md has more.
class M68kJit {
 public:
  // False on a PC with another processor, or when the system gives no memory for code.
  static bool supported();

  explicit M68kJit(M68k& cpu, Bus& bus);
  ~M68kJit();
  M68kJit(const M68kJit&) = delete;
  M68kJit& operator=(const M68kJit&) = delete;

  bool ready() const { return arena_ != nullptr; }
  // Runs until so many instructions are done, or until one comes that the interpreter has to do.
  // Returns how many were done. The caller has looked at interrupts before.
  int run(int instructions);
  // True when the last run ended at an instruction for the interpreter.
  bool wants_step() const { return wants_step_; }

  // The memory map has changed: pages are looked up again.
  void forget_map();
  // Everything that was translated is thrown away.
  void forget_all();
  // The instruction cache was cleared: code that is not what it was is translated again.
  void code_may_have_changed();
  void code_may_have_changed(uint32_t addr, uint32_t size);
  // The interpreter writes here.
  void wrote(uint32_t addr, uint32_t size) {
    if (code_lines_[addr >> 12] | code_lines_[(addr + size - 1) >> 12]) wrote_code(addr, size);
  }
  // Is this plain memory? While an instruction runs on behalf of translated code.
  bool plain(uint32_t addr, uint32_t size, bool write);

  struct Stats {
    uint64_t blocks = 0, instructions = 0, dropped = 0, exits = 0, helped = 0;
  };
  const Stats& stats() const { return stats_; }

  // For tests: condition codes that nothing uses are right too.
  void all_flags(bool on) { all_flags_ = on; }

  struct Retry {};  // thrown by the CPU when such an instruction reaches something else

 private:
  friend struct JitCompiler;
  struct State;
  struct Block;
  struct Site;

  static int help(State* s, uint32_t pc, uint32_t next);
  static uint64_t page_for_read(State* s, uint32_t addr);
  static uint64_t page_for_write(State* s, uint32_t addr);
  uint64_t page(uint32_t addr, uint32_t size, bool write);
  void wrote_code(uint32_t addr, uint32_t size);
  bool code_at(uint32_t addr, uint32_t size) const;
  void state_in();
  void state_out();
  Block* block_at(uint32_t pc);
  void drop(Block* b);
  void clear_jumps();
  void make_stubs();

  M68k& cpu_;
  Bus& bus_;
  uint8_t* arena_ = nullptr;
  size_t arena_used_ = 0, stubs_end_ = 0;
  uint8_t* tables_ = nullptr;
  uint64_t* code_lines_ = nullptr;  // for each page of 4 KB, in which of its 64 lines there is translated code
  State* st_ = nullptr;
  bool wants_step_ = false, all_flags_ = false;
  uint32_t drops_ = 0;
  uint32_t cpu_kind_ = 0;
  std::unordered_map<uint32_t, std::unique_ptr<Block>> blocks_;
  std::unordered_map<uint32_t, std::vector<Block*>> by_page_;
  std::vector<std::unique_ptr<Block>> dead_;
  struct SlowPage {
    uint32_t page = ~0u;
    uint64_t distance = 0;
  };
  SlowPage slow_pages_[2][256];              // reading and writing: pages that cannot be in the tables
  std::vector<uint32_t> known_pages_;        // with an entry in the tables
  std::unordered_set<uint32_t> not_plain_;  // instructions that turned out to reach hardware
  const uint8_t* enter_ = nullptr;
  const uint8_t* leave_ = nullptr;
  const uint8_t* read_thunk_ = nullptr;
  const uint8_t* write_thunk_ = nullptr;
  Stats stats_;
};

}  // namespace a500
