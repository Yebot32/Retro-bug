// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// Tier I NEON semantics the guest's own libc depends on, plus the flag/branch/memory smoke program the
// interpreter's dispatch must keep green. The fixture-based interpreter suite needs the tablet's
// `librb_fixture.so`; these cases need no fixture — the instructions are assembled into a guest page
// here, so the same test runs on every host lane and pins the semantics a real bionic routine
// (jemalloc's extent hash in `extent_lock2`) reaches on every allocation.
//
// The encodings were produced by clang from the mnemonic (see the comments), and the expected lane values
// come from ARM's definition of the instruction, not from a previous run of this interpreter.
#include <unistd.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <memory>
#include <string>

#include "rb/exec/interp.h"
#include "rb/exec/machine_state.h"
#include "rb/mem/guest_memory.h"

namespace {

using namespace rb;

int checks = 0;
int failures = 0;

void fail(const char* what, int line, const std::string& detail = {}) {
  ++failures;
  std::fprintf(stderr, "FAIL  %s  (line %d)%s%s\n", what, line, detail.empty() ? "" : "  ", detail.c_str());
}

#define CHECK(...)                                   \
  do {                                               \
    ++checks;                                        \
    if (!(__VA_ARGS__)) fail(#__VA_ARGS__, __LINE__); \
  } while (0)

#define CHECK_CTX(cond, detail)                   \
  do {                                            \
    ++checks;                                     \
    if (!(cond)) fail(#cond, __LINE__, (detail)); \
  } while (0)

constexpr std::uint32_t kCode = 0x0100'0000;
constexpr std::uint32_t kData = 0x0180'0000;  // a writable page the flag/memory case stores through
constexpr std::uint32_t kStackTop = 0x00ff'f000;
constexpr std::uint32_t kReturn = 0x0fff'fff0;  // never mapped: the executor's sentinel return address

struct Rig {
  std::unique_ptr<mem::GuestMemory> mem;
  std::unique_ptr<exec::InterpExecutor> exec;
  bool ok = false;
};

std::string Hex64(std::uint64_t v) {
  char buf[24];
  std::snprintf(buf, sizeof buf, "0x%016llx", static_cast<unsigned long long>(v));
  return buf;
}

unsigned HostPageShift() {
  const long ps = sysconf(_SC_PAGESIZE);
  unsigned shift = mem::kGuestPageShift;
  if (ps > 0) {
    while ((static_cast<long>(1) << shift) < ps) ++shift;
  }
  return shift;
}

Rig build() {
  Rig rig;
  mem::AddressModel model;
  model.kind = mem::AddressModel::kBiased;
  model.host_page_shift = HostPageShift();
  std::string err;
  rig.mem = mem::GuestMemory::Create(32u << 20, model, &err);
  if (!rig.mem) {
    fail("guest window creation failed", __LINE__, err);
    return rig;
  }
  // Read+write, not exec: the interpreter decodes by reading the bytes, and macOS refuses PROT_EXEC on an
  // out-of-line anonymous block (a page the window could not serve in place on a 16 KiB granule).
  if (!rig.mem->Map(kCode, mem::kGuestPage, mem::kRead | mem::kWrite, &err) ||
      !rig.mem->Map(kData, mem::kGuestPage, mem::kRead | mem::kWrite, &err) ||
      !rig.mem->Map(kStackTop - 0x4000, 0x4000, mem::kRead | mem::kWrite, &err)) {
    fail("could not map the code page, data page or stack", __LINE__, err);
    return rig;
  }
  rig.exec = std::make_unique<exec::InterpExecutor>(*rig.mem, kReturn);
  rig.ok = true;
  return rig;
}

/// Runs `program` from the code page with the caller's register state — including the D registers the case
/// prepared — and returns the outcome.
exec::RunResult Run(Rig& rig, const std::uint8_t* program, std::size_t len, exec::MachineState& state) {
  if (!rig.mem->Write(kCode, program, len)) {
    fail("could not write the program", __LINE__);
    return exec::RunResult{};
  }
  state.mode = isa::Mode::Thumb;
  state.pc = kCode;
  state.r[15] = kCode;
  state.r[13] = kStackTop;
  state.r[14] = kReturn;
  return rig.exec->Run(state, 1000);
}

/// `vshl.i32 d16, d2, #0x1` — clang assembles it to 0xefe10512, the instruction at libc.so+0x5ee72 in the
/// iPad's own bionic (jemalloc's extent hash, on every allocation). Tier I stopped with
/// "VectorLogicalShiftLeft32: no Tier I semantics yet" and KitKat's first post-load malloc died with it.
void vshl_i32_shifts_each_lane_left() {
  Rig rig = build();
  if (!rig.ok) return;
  // vshl.i32 d16, d2, #1 ; bx lr
  const std::uint8_t program[] = {0xe1, 0xef, 0x12, 0x05, 0x70, 0x47};
  exec::MachineState in{};
  in.d[2] = 0x8000'0001'0000'0001ull;
  const exec::RunResult rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK_CTX(in.d[16] == 0x0000'0002'0000'0002ull,
            "d16 = " + Hex64(in.d[16]) + ": each 32-bit lane shifted left by one, the top bit dropped");
}

/// The shift count is a constant in the encoding: `vshl.i32 d16, d2, #0x1f` (clang: 0xefff0512) keeps only
/// bit 0 of each lane, in bit 31.
void vshl_i32_shift_amount_masks_the_lane() {
  Rig rig = build();
  if (!rig.ok) return;
  const std::uint8_t program[] = {0xff, 0xef, 0x12, 0x05, 0x70, 0x47};
  exec::MachineState in{};
  in.d[2] = 0x0000'0003'0000'0001ull;
  const exec::RunResult rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK_CTX(in.d[16] == 0x8000'0000'8000'0000ull, "d16 = " + Hex64(in.d[16]) + ": each lane's bit 0 to bit 31");
}

/// The 16-bit form over a Q register: `vshl.i16 q3, q1, #0x3` (clang: 0xef936552) shifts all eight lanes,
/// which is where a lane-width mix-up between the D halves shows up.
void vshl_i16_shifts_both_halves_of_the_quad() {
  Rig rig = build();
  if (!rig.ok) return;
  const std::uint8_t program[] = {0x93, 0xef, 0x52, 0x65, 0x70, 0x47};
  exec::MachineState in{};
  in.d[2] = 0x0001'0002'0003'0004ull;  // lanes, low first: 0x0004 0x0003 0x0002 0x0001
  in.d[3] = 0x8001'8002'8003'8004ull;  // top bits fall out of the lane
  const exec::RunResult rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK_CTX(in.d[6] == 0x0008'0010'0018'0020ull, "d6 = " + Hex64(in.d[6]) + ": q3's low half");
  CHECK_CTX(in.d[7] == 0x0008'0010'0018'0020ull, "d7 = " + Hex64(in.d[7]) + ": q3's high half");
}

/// Regression coverage for the interpreter's just-landed dispatch optimization, on the paths it touches:
/// `cmp` must publish the flags its own subtraction produced, `bne` must read those flags, and the
/// store/load pair must reach the guest data page. The failure leg returns through the same `bx lr` with
/// r0 = 0, so a wrong condition shows up as a wrong final register rather than a different stop reason;
/// the register *and* the stored word are asserted, so a load that never occurs cannot hide behind a
/// correct-looking sum.
void conditions_and_memory_round_trip() {
  Rig rig = build();
  if (!rig.ok) return;
  // movs r1, #5 ; str r1, [r2] ; ldr r3, [r2] ; cmp r3, #5 ; bne fail ; add r0, r1, r3 ; bx lr
  // fail: movs r0, #0 ; bx lr
  const std::uint8_t program[] = {
      0x05, 0x21,              // 0x2105        movs r1, #5
      0x11, 0x60,              // 0x6011        str r1, [r2]
      0x13, 0x68,              // 0x6813        ldr r3, [r2]
      0x05, 0x2b,              // 0x2b05        cmp r3, #5
      0x02, 0xd1,              // 0xd102        bne fail (target 0x10 - (pc 0x8 + 4) = 4, imm8 = 2)
      0x01, 0xeb, 0x03, 0x00,  // 0xeb01 0x0003 add.w r0, r1, r3
      0x70, 0x47,              // 0x4770        bx lr
      // fail:
      0x00, 0x20,              // 0x2000        movs r0, #0
      0x70, 0x47,              // 0x4770        bx lr
  };
  exec::MachineState in{};
  in.r[2] = kData;
  const exec::RunResult rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK_CTX(in.r[0] == 10, "r0 = " + Hex64(in.r[0]) + ": the taken path's r1 + r3, not the fail leg's 0");
  CHECK_CTX(in.r[3] == 5, "r3 = " + Hex64(in.r[3]) + ": the word loaded back from the data page");
  std::uint32_t stored = 0;
  CHECK_CTX(rig.mem->Read(kData, &stored, sizeof stored) && stored == 5,
            "data[" + Hex64(kData) + "] = " + Hex64(stored) + ": the word str wrote");
}

void reciprocal_estimate_and_step_match_neon_lanes() {
  Rig rig = build();
  if (!rig.ok) return;
  // vrecpe.f32 q1, q0; vrecps.f32 q2, q1, q0; bx lr
  const std::uint8_t program[] = {0xbb, 0xff, 0x40, 0x25, 0x02, 0xef, 0x50, 0x4f, 0x70, 0x47};
  exec::MachineState in{};
  in.d[0] = 0x4000'0000'3f80'0000ull;  // 1, 2
  in.d[1] = 0xc000'0000'bf80'0000ull;  // -1, -2
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[2] == 0x3eff'8000'3f7f'8000ull);
  CHECK(in.d[3] == 0xbeff'8000'bf7f'8000ull);
  CHECK(in.d[4] == 0x3f80'4000'3f80'4000ull);
  CHECK(in.d[5] == in.d[4]);
}

void reciprocal_estimate_uses_only_the_two_d_lanes() {
  Rig rig = build();
  if (!rig.ok) return;
  const std::uint8_t program[] = {0xbb, 0xff, 0x00, 0x45, 0x70, 0x47};  // vrecpe.f32 d4, d0; bx lr
  exec::MachineState in{};
  in.d[0] = 0x7f80'0001'3f80'0000ull;  // 1, signalling NaN
  in.d[5] = 0x0123'4567'89ab'cdefull;
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[4] == 0x7fc0'0000'3f7f'8000ull);
  CHECK(in.d[5] == 0x0123'4567'89ab'cdefull);
  CHECK((in.fpscr & 0x9f) == 1);  // Invalid operation from the NaN, no divide-by-zero from padding.
}

void vector_extract_crosses_the_width_of_each_register() {
  Rig rig = build();
  if (!rig.ok) return;
  // vext.32 d4, d0, d2, #1; vext.8 q3, q0, q1, #11; bx lr
  const std::uint8_t program[] = {0xb0, 0xef, 0x02, 0x44, 0xb0, 0xef, 0x42, 0x6b, 0x70, 0x47};
  exec::MachineState in{};
  in.d[0] = 0x0706'0504'0302'0100ull;
  in.d[1] = 0x0f0e'0d0c'0b0a'0908ull;
  in.d[2] = 0x1716'1514'1312'1110ull;
  in.d[3] = 0x1f1e'1d1c'1b1a'1918ull;
  in.d[5] = 0x0123'4567'89ab'cdefull;
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[4] == 0x1312'1110'0706'0504ull);
  CHECK(in.d[5] == 0x0123'4567'89ab'cdefull);
  CHECK(in.d[6] == 0x1211'100f'0e0d'0c0bull);
  CHECK(in.d[7] == 0x1a19'1817'1615'1413ull);
}

void vector_comparisons_produce_lane_masks() {
  Rig rig = build();
  if (!rig.ok) return;
  // vcgt.s32 q2, q0, q1; vceq.i32 q3, q0, q1; bx lr
  const std::uint8_t program[] = {0x20, 0xef, 0x42, 0x43, 0x20, 0xff, 0x52, 0x68, 0x70, 0x47};
  exec::MachineState in{};
  in.d[0] = 0x0000'0001'ffff'ffffull;  // -1, 1
  in.d[1] = 0x8000'0000'ffff'ffffull;  // -1, INT32_MIN
  in.d[2] = 0x0000'0000'ffff'ffffull;  // -1, 0
  in.d[3] = 0x7fff'ffff'ffff'fffeull;  // -2, INT32_MAX
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[4] == 0xffff'ffff'0000'0000ull);
  CHECK(in.d[5] == 0x0000'0000'ffff'ffffull);
  CHECK(in.d[6] == 0x0000'0000'ffff'ffffull);
  CHECK(in.d[7] == 0);
}

void reciprocal_square_root() {
  Rig rig = build();
  if (!rig.ok) return;
  // VRSQRTE.F32 d1,d0; VRSQRTS.F32 d2,d0,d0; BX LR
  const std::uint8_t program[] = {0xbb,0xff,0x80,0x15, 0x20,0xef,0x10,0x2f, 0x70,0x47};
  exec::MachineState in{};
  in.d[0] = 0x400000003f800000ull;  // 1 and 2
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  const auto one = static_cast<std::uint32_t>(in.d[1]);
  const auto two = in.d[1] >> 32;
  CHECK(one >= 0x3f7f0000u && one <= 0x3f800000u);
  CHECK(two >= 0x3f340000u && two <= 0x3f360000u);
  CHECK(in.d[2] == 0xbf0000003f800000ull);  // (3 - x*x) / 2
  CHECK((in.fpscr & 2u) == 0);  // padding must not raise divide-by-zero
}

void widening_products_and_pair_sums() {
  Rig rig = build();
  if (!rig.ok) return;
  // VMULL.{u16,s16,u32,s8} q1..q4,d0,d1; VPADD.I32 d10,d0,d1; BX LR.
  const std::uint8_t program[] = {0x90,0xff,0x01,0x2c, 0x90,0xef,0x01,0x4c,
                                  0xa0,0xff,0x01,0x6c, 0x80,0xef,0x01,0x8c, 0x20,0xef,0x11,0xab, 0x70,0x47};
  exec::MachineState in{};
  in.d[0] = UINT64_MAX;
  in.d[1] = 0x0004000300020001ull;
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[2] == 0x0001fffe0000ffffull && in.d[3] == 0x0003fffc0002fffdull);
  CHECK(in.d[4] == 0xfffffffeffffffffull && in.d[5] == 0xfffffffcfffffffdull);
  CHECK(in.d[6] == 0xffffffffull * 0x20001 && in.d[7] == 0xffffffffull * 0x40003);
  CHECK(in.d[8] == 0x0000fffe0000ffffull && in.d[9] == 0x0000fffc0000fffdull);
  CHECK(in.d[10] == 0x00060004fffffffeull);
}

void reverse_lane_groups() {
  Rig rig = build();
  if (!rig.ok) return;
  // VREV32.8 q1,q0; VREV64.16 q2,q0; VREV16.8 q3,q0; BX LR
  const std::uint8_t program[] = {0xb0,0xff,0xc0,0x20, 0xb4,0xff,0x40,0x40, 0xb0,0xff,0x40,0x61, 0x70,0x47};
  exec::MachineState in{};
  in.d[0] = 0x0706050403020100ull;
  in.d[1] = 0x1716151413121110ull;
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[2] == 0x0405060700010203ull && in.d[3] == 0x1415161710111213ull);
  CHECK(in.d[4] == 0x0100030205040706ull);
  CHECK(in.d[6] == 0x0607040502030001ull);
}

void paired_add_and_integer_extrema() {
  Rig rig = build();
  if (!rig.ok) return;
  // VPADDL.{u8,s8,u16,s16,u32,s32} q1..q6,q0; VMIN.S32 q7,q0,q1; VMAX.U8 q8,q0,q1; BX LR.
  const std::uint8_t program[] = {0xb0,0xff,0xc0,0x22, 0xb0,0xff,0x40,0x42, 0xb4,0xff,0xc0,0x62,
                                  0xb4,0xff,0x40,0x82, 0xb8,0xff,0xc0,0xa2, 0xb8,0xff,0x40,0xc2,
                                  0x20,0xef,0x52,0xe6, 0x40,0xff,0x42,0x06, 0x70,0x47};
  exec::MachineState in{};
  in.d[0] = UINT64_MAX;
  in.d[1] = 0x0706050403020100ull;
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[2] == 0x01fe01fe01fe01feull && in.d[3] == 0x000d000900050001ull);
  CHECK(in.d[4] == 0xfffefffefffefffeull);
  CHECK(in.d[6] == 0x0001fffe0001fffeull);
  CHECK(in.d[8] == 0xfffffffefffffffeull);
  CHECK(in.d[10] == 0x1fffffffeull);
  CHECK(in.d[12] == 0xfffffffffffffffeull);
  CHECK(in.d[14] == UINT64_MAX && in.d[15] == in.d[3]);
  CHECK(in.d[16] == UINT64_MAX && in.d[17] == 0x070d050903050101ull);
}

void zip_and_unzip_use_the_correct_vector_width() {
  Rig rig = build();
  if (!rig.ok) return;
  // vuzp.8 d0,d1; vzip.8 d2,d3; vuzp.16 q2,q3; vzip.32 q4,q5; bx lr
  const std::uint8_t program[] = {0xb2, 0xff, 0x01, 0x01, 0xb2, 0xff, 0x83, 0x21,
                                  0xb6, 0xff, 0x46, 0x41, 0xba, 0xff, 0xca, 0x81, 0x70, 0x47};
  exec::MachineState in{};
  in.d[0] = 0x0706050403020100ull;
  in.d[1] = 0x0f0e0d0c0b0a0908ull;
  in.d[2] = in.d[0];
  in.d[3] = 0x1716151413121110ull;
  in.d[4] = 0x0003000200010000ull;
  in.d[5] = 0x0007000600050004ull;
  in.d[6] = 0x0013001200110010ull;
  in.d[7] = 0x0017001600150014ull;
  in.d[8] = 0x0000000100000000ull;
  in.d[9] = 0x0000000300000002ull;
  in.d[10] = 0x0000001100000010ull;
  in.d[11] = 0x0000001300000012ull;
  const auto rr = Run(rig, program, sizeof program, in);
  CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
  CHECK(in.d[0] == 0x0e0c0a0806040200ull);
  CHECK(in.d[1] == 0x0f0d0b0907050301ull);
  CHECK(in.d[2] == 0x1303120211011000ull);
  CHECK(in.d[3] == 0x1707160615051404ull);
  CHECK(in.d[4] == 0x0006000400020000ull);
  CHECK(in.d[5] == 0x0016001400120010ull);
  CHECK(in.d[6] == 0x0007000500030001ull);
  CHECK(in.d[7] == 0x0017001500130011ull);
  CHECK(in.d[8] == 0x0000001000000000ull);
  CHECK(in.d[9] == 0x0000001100000001ull);
  CHECK(in.d[10] == 0x0000001200000002ull);
  CHECK(in.d[11] == 0x0000001300000003ull);
}

// Reuse one read-only block with different data and flags. Writable test
// pages normally skip the cache, so an ordinary one-shot test misses this path.
void cached_operands_follow_live_state() {
  Rig rig = build();
  if (!rig.ok) return;
  std::string err;
  // Thumb: adds r0, #1; eors r1, r0; bx lr.
  const std::uint8_t program[] = {0x01, 0x30, 0x41, 0x40, 0x70, 0x47};
  CHECK(rig.mem->Write(kCode, program, sizeof program));
  CHECK_CTX(rig.mem->Protect(kCode, mem::kGuestPage, mem::kRead, &err), err);
  const auto run = [&](std::uint32_t initial, std::uint32_t increment) {
    exec::MachineState state{};
    state.mode = isa::Mode::Thumb;
    state.pc = state.r[15] = kCode;
    state.r[13] = kStackTop;
    state.r[14] = kReturn;
    state.r[0] = initial;
    state.r[1] = 1;
    const auto result = rig.exec->Run(state, 1000);
    CHECK_CTX(result.reason == exec::StopReason::Returned, result.detail);
    CHECK(state.r[0] == initial + increment);
    CHECK(state.r[1] == ((initial + increment) ^ 1u));
    CHECK(((state.cpsr >> 30) & 1u) == (state.r[1] == 0));
    CHECK(((state.cpsr >> 29) & 1u) == (state.r[0] < initial));
  };
  run(9, 1);
  run(0, 1);
  run(UINT32_MAX, 1);
  run(0x7fffffffu, 1);
  rig.exec->Invalidate(kCode, kCode + mem::kGuestPage);
  CHECK_CTX(rig.mem->Protect(kCode, mem::kGuestPage, mem::kRead | mem::kWrite, &err), err);
  const std::uint8_t two = 2;
  CHECK(rig.mem->Write(kCode, &two, 1));
  CHECK_CTX(rig.mem->Protect(kCode, mem::kGuestPage, mem::kRead, &err), err);
  run(1, 2);
  run(UINT32_MAX, 2);
}

void transpose_lanes() {
  const auto check = [](std::uint8_t opcode, std::uint8_t regs, std::uint64_t d0, std::uint64_t d1,
                        std::uint64_t d2, std::uint64_t d3) {
    Rig rig = build();
    if (!rig.ok) return;
    // Thumb VTRN q0, q1 or d0, d2 followed by bx lr.
    const std::uint8_t program[] = {opcode, 0xff, regs, 0x00, 0x70, 0x47};
    exec::MachineState in{};
    in.d[0] = 0x0706050403020100ull;
    in.d[1] = 0x0f0e0d0c0b0a0908ull;
    in.d[2] = 0x1716151413121110ull;
    in.d[3] = 0x1f1e1d1c1b1a1918ull;
    const auto result = Run(rig, program, sizeof program, in);
    CHECK_CTX(result.reason == exec::StopReason::Returned, result.detail);
    CHECK_CTX(in.d[0] == d0, Hex64(in.d[0]));
    CHECK_CTX(in.d[1] == d1, Hex64(in.d[1]));
    CHECK_CTX(in.d[2] == d2, Hex64(in.d[2]));
    CHECK_CTX(in.d[3] == d3, Hex64(in.d[3]));
  };
  check(0xba, 0xc2, 0x1312111003020100ull, 0x1b1a19180b0a0908ull,
        0x1716151407060504ull, 0x1f1e1d1c0f0e0d0cull);
  check(0xb6, 0xc2, 0x1514050411100100ull, 0x1d1c0d0c19180908ull,
        0x1716070613120302ull, 0x1f1e0f0e1b1a0b0aull);
  check(0xb2, 0x82, 0x1606140412021000ull, 0x0f0e0d0c0b0a0908ull,
        0x1707150513031101ull, 0x1f1e1d1c1b1a1918ull);
}

void arm_crypto_extension() {
  Rig rig = build();
  if (!rig.ok) return;
  // AESE q0,q1 / AESMC q2,q0 / AESIMC q3,q2 / AESD q3,q1 / BX lr
  const std::uint8_t code[] = {0xb0,0xff,0x02,0x03, 0xb0,0xff,0x80,0x43,
                               0xb0,0xff,0xc4,0x63, 0xb0,0xff,0x42,0x63, 0x70,0x47};
  exec::MachineState in{};
  in.d[6] = in.d[7] = ~0ull;
  const auto result = Run(rig, code, sizeof code, in);
  CHECK_CTX(result.reason == exec::StopReason::Returned, result.detail);
  CHECK(in.d[0] == 0x6363636363636363ull && in.d[1] == in.d[0]);
  CHECK(in.d[4] == in.d[0] && in.d[5] == in.d[1]);
  CHECK(in.d[6] == 0 && in.d[7] == 0);
}

void table_lookup() {
  Rig rig = build();
  if (!rig.ok) return;
  // VTBL.8 d0,{d2-d5},d1 / VTBX.8 d6,{d2},d1 / BX lr.
  const std::uint8_t code[] = {0xb2, 0xff, 0x01, 0x0b, 0xb2, 0xff, 0x41, 0x68, 0x70, 0x47};
  exec::MachineState in{};
  in.d[1] = 0xff201f1810080700ull;
  in.d[2] = 0x0807060504030201ull;
  in.d[3] = 0x100f0e0d0c0b0a09ull;
  in.d[4] = 0x1817161514131211ull;
  in.d[5] = 0x201f1e1d1c1b1a19ull;
  in.d[6] = 0x8877665544332211ull;
  const auto result = Run(rig, code, sizeof code, in);
  CHECK_CTX(result.reason == exec::StopReason::Returned, result.detail);
  CHECK_CTX(in.d[0] == 0x0000201911090801ull, Hex64(in.d[0]));
  CHECK_CTX(in.d[6] == 0x8877665544330801ull, Hex64(in.d[6]));
}

void half_conversion() {
  Rig rig = build();
  if (!rig.ok) return;
  // Thumb VCVT.F32.F16 q1,d0 / VCVT.F16.F32 d4,q1 / BX lr.
  const std::uint8_t code[] = {0xb6, 0xff, 0x00, 0x27, 0xb6, 0xff, 0x02, 0x46, 0x70, 0x47};
  exec::MachineState in{};
  in.d[0] = 0x04008000c0003c00ull;  // 1, -2, -0, minimum normal half
  in.d[5] = 0x1122334455667788ull;
  const auto result = Run(rig, code, sizeof code, in);
  CHECK_CTX(result.reason == exec::StopReason::Returned, result.detail);
  CHECK_CTX(in.d[2] == 0xc00000003f800000ull, Hex64(in.d[2]));
  CHECK_CTX(in.d[3] == 0x3880000080000000ull, Hex64(in.d[3]));
  CHECK_CTX(in.d[4] == 0x04008000c0003c00ull, Hex64(in.d[4]));
  CHECK(in.d[5] == 0x1122334455667788ull);
}

void immediate_right_shifts() {
  const auto check = [](std::uint8_t op, std::uint8_t prefix, std::uint8_t src,
                        std::uint64_t lo, std::uint64_t hi, std::uint64_t want_lo, std::uint64_t want_hi) {
    Rig rig = build();
    if (!rig.ok) return;
    // VSHR q0, q1, #imm followed by bx lr (Thumb).
    const std::uint8_t program[] = {op, prefix, src, 0x00, 0x70, 0x47};
    exec::MachineState in{};
    in.d[2] = lo;
    in.d[3] = hi;
    const auto result = Run(rig, program, sizeof program, in);
    CHECK_CTX(result.reason == exec::StopReason::Returned, result.detail);
    CHECK_CTX(in.d[0] == want_lo, Hex64(in.d[0]));
    CHECK_CTX(in.d[1] == want_hi, Hex64(in.d[1]));
  };
  check(0x8f, 0xef, 0x52, 0x807fff01807fff01ull, 0x03, 0xc03fff00c03fff00ull, 1);
  check(0x90, 0xef, 0x52, 0x80007fffffff0001ull, 0, 0xffff0000ffff0000ull, 0);
  check(0xbc, 0xef, 0x52, 0x800000007fffffffull, 0xffffffff00000010ull,
        0xf800000007ffffffull, 0xffffffff00000001ull);
  check(0x80, 0xef, 0xd2, 1ull << 63, 1, ~0ull, 0);
  check(0x80, 0xff, 0xd2, ~0ull, 1, 0, 0);
}

}  // namespace

static void scalar_saturation_and_sticky_q() {
  Rig rig = build();
  if (!rig.ok) return;
  // usat r0,#8,r0; ssat r1,#8,r1; usat r2,#0,r2; ssat r3,#32,r3; bx lr
  const std::uint8_t program[] = {0x80,0xf3,0x08,0x00, 0x01,0xf3,0x07,0x01,
                                  0x82,0xf3,0x00,0x02, 0x03,0xf3,0x1f,0x03, 0x70,0x47};
  constexpr unsigned q = 1u << 27;
  struct Case { unsigned a, b, c, initial, ra, rb, expected; };
  for (auto t : {Case{255,127,0,0,255,127,0}, Case{0,0xffffff80,0,q,0,0xffffff80,q},
                 Case{256,0,0,0,255,0,q}, Case{0xffffffff,0,0,0,0,0,q},
                 Case{7,128,0,0,7,127,q}, Case{7,0xffffff7f,0,0,7,0xffffff80,q},
                 Case{7,0,1,0,7,0,q}}) {
    exec::MachineState in{};
    in.cpsr |= t.initial;
    in.r[0] = t.a;
    in.r[1] = t.b;
    in.r[2] = t.c;
    in.r[3] = 0x80000000;
    auto rr = Run(rig, program, sizeof program, in);
    CHECK_CTX(rr.reason == exec::StopReason::Returned, rr.detail);
    CHECK(in.r[0] == t.ra && in.r[1] == t.rb && in.r[2] == 0 && in.r[3] == 0x80000000);
    CHECK((in.cpsr & q) == t.expected);
  }
}

int main() {
  scalar_saturation_and_sticky_q();
  cached_operands_follow_live_state();
  transpose_lanes();
  arm_crypto_extension();
  table_lookup();
  half_conversion();
  immediate_right_shifts();
  reciprocal_square_root();
  widening_products_and_pair_sums();
  reverse_lane_groups();
  paired_add_and_integer_extrema();
  vshl_i32_shifts_each_lane_left();
  vshl_i32_shift_amount_masks_the_lane();
  vshl_i16_shifts_both_halves_of_the_quad();
  reciprocal_estimate_and_step_match_neon_lanes();
  reciprocal_estimate_uses_only_the_two_d_lanes();
  vector_extract_crosses_the_width_of_each_register();
  vector_comparisons_produce_lane_masks();
  zip_and_unzip_use_the_correct_vector_width();
  conditions_and_memory_round_trip();
  std::printf("%d checks, %d failures\n", checks, failures);
  return failures == 0 ? 0 : 1;
}
