/*
 * RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
 *
 * Tier J's block history: what was translated last run is translated ahead of its first use this run,
 * only when the guest bytes are still the same.
 */
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <memory>
#include <string>

#include "rb/exec/jit.h"
#include "rb/mem/guest_memory.h"

namespace {

using namespace rb;

int checks = 0, failures = 0;
#define CHECK(cond)                                      \
  do {                                                   \
    ++checks;                                            \
    if (!(cond)) {                                       \
      ++failures;                                        \
      std::printf("FAIL line %d: %s\n", __LINE__, #cond); \
    }                                                    \
  } while (0)

constexpr exec::GuestAddr kReturnAddress = 0x00c0'0000u;
constexpr exec::GuestAddr kF = 0x0001'0000u, kG = 0x0001'0100u;
constexpr const char* kPath = "/data/local/tmp/rb_block_history_test.bin";
constexpr std::uint32_t kBxLr = 0xe12f'ff1eu;
std::uint32_t MovR0(std::uint32_t imm) { return 0xe3a0'0000u | imm; }

std::unique_ptr<mem::GuestMemory> Memory() {
  mem::AddressModel model;
  model.kind = mem::AddressModel::kBiased;
  model.host_page_shift = 0;
  while ((1l << model.host_page_shift) < sysconf(_SC_PAGESIZE)) ++model.host_page_shift;
  std::string err;
  auto mem = mem::GuestMemory::Create(32u << 20, model, &err);
  if (mem && !mem->Map(kF, 0x4000, mem::kRead | mem::kWrite, &err)) mem.reset();
  if (!mem) std::printf("FAIL: no guest memory: %s\n", err.c_str());
  return mem;
}

void Function(mem::GuestMemory& mem, exec::GuestAddr at, std::uint32_t value) {
  const std::uint32_t code[2] = {MovR0(value), kBxLr};
  CHECK(mem.Write(at, code, sizeof code));
}

std::uint32_t Call(exec::JitExecutor& jit, exec::GuestAddr at) {
  exec::MachineState s{};
  s.pc = s.r[15] = at;
  s.mode = isa::Mode::Arm;
  s.r[14] = kReturnAddress;
  const exec::RunResult r = jit.Run(s, 1000);
  CHECK(r.reason == exec::StopReason::Returned);
  return s.r[0];
}

/// One run that uses both functions, so both are in the history.
void Record(mem::GuestMemory& mem) {
  std::remove(kPath);
  Function(mem, kF, 1);
  Function(mem, kG, 2);
  exec::JitExecutor jit(mem, kReturnAddress);
  jit.SetHistory(kPath);
  CHECK(Call(jit, kF) == 1);
  CHECK(Call(jit, kG) == 2);
  CHECK(jit.precompiled() == 0);
}

void a_remembered_neighbour_is_translated_before_its_first_call() {
  auto mem = Memory();
  Record(*mem);
  exec::JitExecutor jit(*mem, kReturnAddress);
  jit.SetHistory(kPath);
  CHECK(Call(jit, kF) == 1);
  CHECK(Call(jit, kF) == 1);  // the queue drains on the way into a Run
  CHECK(jit.precompiled() == 1);
  const auto before = jit.translated();
  CHECK(Call(jit, kG) == 2);
  CHECK(jit.translated() == before);
}

void changed_bytes_are_not_translated_ahead() {
  auto mem = Memory();
  Record(*mem);
  Function(*mem, kG, 7);
  exec::JitExecutor jit(*mem, kReturnAddress);
  jit.SetHistory(kPath);
  CHECK(Call(jit, kF) == 1);
  CHECK(Call(jit, kF) == 1);
  CHECK(jit.precompiled() == 0);
  CHECK(Call(jit, kG) == 7);
}

void invalidation_drops_a_block_translated_ahead() {
  auto mem = Memory();
  Record(*mem);
  exec::JitExecutor jit(*mem, kReturnAddress);
  jit.SetHistory(kPath);
  Call(jit, kF);
  Call(jit, kF);
  CHECK(jit.precompiled() == 1);
  Function(*mem, kG, 9);
  jit.Invalidate(kG, kG + 8);
  CHECK(Call(jit, kG) == 9);
}

void a_damaged_file_is_ignored_and_replaced() {
  auto mem = Memory();
  Function(*mem, kF, 1);
  Function(*mem, kG, 2);
  if (FILE* f = std::fopen(kPath, "wb")) {
    std::fputs("not a history file at all", f);
    std::fclose(f);
  }
  {
    exec::JitExecutor jit(*mem, kReturnAddress);
    jit.SetHistory(kPath);
    CHECK(Call(jit, kF) == 1);
    CHECK(Call(jit, kG) == 2);
  }
  exec::JitExecutor jit(*mem, kReturnAddress);
  jit.SetHistory(kPath);
  Call(jit, kF);
  Call(jit, kF);
  CHECK(jit.precompiled() == 1);
}

void a_record_cut_short_by_a_kill_does_not_misalign_later_ones() {
  auto mem = Memory();
  Record(*mem);
  if (FILE* f = std::fopen(kPath, "ab")) {
    std::fputs("cut", f);
    std::fclose(f);
  }
  Function(*mem, kG + 0x100, 3);
  {
    exec::JitExecutor jit(*mem, kReturnAddress);
    jit.SetHistory(kPath);
    CHECK(Call(jit, kG + 0x100) == 3);
  }
  exec::JitExecutor jit(*mem, kReturnAddress);
  jit.SetHistory(kPath);
  Call(jit, kF);
  Call(jit, kF);
  CHECK(jit.precompiled() == 2);
}

/// The refusal of an instruction Tier J declines is raised while translating it, so such a block must be
/// translated when it is run and not before.
void a_refused_instruction_is_still_reported_when_it_is_reached() {
  constexpr std::uint32_t kLdmUser = 0xe8d0'0001u;  // ldm r0, {r0}^
  auto mem = Memory();
  std::remove(kPath);
  Function(*mem, kF, 1);
  const std::uint32_t code[2] = {MovR0(5), kLdmUser};  // the block has bytes to remember
  CHECK(mem->Write(kG, code, sizeof code));
  const auto reached = [](exec::JitExecutor& jit) {
    exec::MachineState s{};
    s.pc = s.r[15] = kG;
    s.mode = isa::Mode::Arm;
    s.r[14] = kReturnAddress;
    return jit.Run(s, 1000).reason;
  };
  {
    exec::JitExecutor jit(*mem, kReturnAddress);
    jit.SetHistory(kPath);
    Call(jit, kF);
    CHECK(reached(jit) == exec::StopReason::Unimplemented);
  }
  exec::JitExecutor jit(*mem, kReturnAddress);
  jit.SetHistory(kPath);
  Call(jit, kF);
  Call(jit, kF);
  CHECK(jit.precompiled() == 0);
  CHECK(reached(jit) == exec::StopReason::Unimplemented);
}

}  // namespace

int main() {
  a_remembered_neighbour_is_translated_before_its_first_call();
  changed_bytes_are_not_translated_ahead();
  invalidation_drops_a_block_translated_ahead();
  a_damaged_file_is_ignored_and_replaced();
  a_record_cut_short_by_a_kill_does_not_misalign_later_ones();
  a_refused_instruction_is_still_reported_when_it_is_reached();
  std::remove(kPath);
  std::printf("block history: %d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
