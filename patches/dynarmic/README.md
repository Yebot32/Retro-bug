# patches/dynarmic/

RetroBug's changes to the vendored dynarmic fork (`external/dynarmic`, pinned per
`external/PROVENANCE.md`), one patch per change, oldest first. AD-14's rule and this directory's
rules (`../README.md`) apply: the tree stays otherwise byte-identical to the pinned commit, and
`diff -r` between the in-tree copy and upstream must be explicable entirely by the patches here.

Until 2026-10-03 this directory existed as a rule with no contents: 0001 lived only as an in-place
edit (commit `ce607df`), discovered by a provenance audit, and 0002 was written as an edit directly.
Both are captured here now; the re-import procedure's "port any RetroBug change that must survive
into `patches/`" step is what these files exist to make mechanical.

## How these are applied

Nothing applies them automatically. The paths inside each patch are rooted at `src/dynarmic/...`, so
they apply from inside `external/dynarmic`:

```
git -C external/dynarmic apply -p1 ../../patches/dynarmic/0002-<name>.patch
```

or from the repository root with `--directory=external/dynarmic`. Each patch is checked against the
tree with `git apply --check --reverse --directory=external/dynarmic <patch>`, which succeeds only
while the patch and the in-tree bytes still agree — the cheap version of AD-14's `diff -r` rule, and
the check that says whether a re-import would silently drop something.

## 0001-thumb32-acquire-exclusive-ldaex-decoder-rows.patch

**Why:** the Thumb-32 decoder table had `LDREX`/`LDREXB`/`LDREXH`/`LDREXD` but none of the
acquire forms (`LDAEX*`), while the ARM-state table (`decoder/arm.inc`) had all eight. bionic's
`pthread_mutex_lock`/`pthread_mutex_trylock` are Thumb, so every mutex operation in a real guest
libc reached these four encodings and the front end declined them — measured as the wall in
`docs/30` §Step 40-46 bring-up.

**Retire when:** the pinned upstream grows the same four rows (compare `thumb32.inc` at re-import).

## 0002-arm64-callback-only-memory-abort-check.patch

**Why:** the AArch64 back end honours `UserConfig::check_halt_on_memory_access` on the fastmem and
inline-page-table emit paths, both of which end with `emit_check_memory_abort` — a check of the
`MemoryAbort` halt reason that restores PC to the faulting instruction and leaves the block. The
callback-only path (what an embedder without `fastmem_pointer` or a `page_table` gets, which is
RetroBug's configuration) emitted the memory callback call and nothing after it: a faulting access
raised `MemoryAbort`, and the rest of the block still executed with zero-filled loads and a PC that
only surfaced the fault at the next halt-tested point. This patch appends the same abort check to
the four `CallbackOnlyEmit*Memory` emitters, gated on the flag the other paths already consult, so
a config that asks "halt after every data access" gets it on every data-access path.

**Retire when:** upstream routes the callback-only paths through `emit_check_memory_abort` the way
it does the fastmem paths (or when RetroBug supplies a page table and the inline paths serve every
access).

## 0003-arm64-coprocessor-callback-halt-check.patch

**Why:** the same gap as 0002, on the other host callback a guest can reach. `CallCoprocCallback`
emitted the call and nothing after it, so a coprocessor access RetroBug refuses — anything `p15`
other than the thread-pointer register (`core/exec/jit.cpp`'s `Arm15Coprocessor::Refuse`) — recorded
the refusal and raised `HaltReason::UserDefined1`, and the block then ran on with the callback's
zero in the destination register. Tier I stops at the instruction, so the two tiers also disagreed
about where the same bytes stop. The patch adds `EmitA32CheckCallbackHalt` (a `UserDefined1` check
that restores the containing block's PC and leaves the block) and calls it after the callback, gated
on the same `check_halt_on_memory_access` flag 0002 uses. It is a separate patch from 0002 because it
touches the coprocessor emitter rather than the memory ones, and because it can be retired
independently.

**Retire when:** upstream gives the coprocessor callback path a halt re-test of its own, or when
RetroBug stops registering a coprocessor that can refuse (neither is true today: `conf.coprocessors[15]`
is set, and `EmitCoprocessorException` is an unconditional `ASSERT_FALSE` here, so a refusal path is
required).

## 0004-arm64-fpscr-write-installs-fpcr.patch

**Why:** the prelude installs the host `FPCR` once per `Run()` from the JIT state's
`upper_location_descriptor` (`a32_address_space.cpp:252-256`, `:290-294`), and the block emitters that
compare `rounding_mode == ctx.FPCR().RMode()` rely on that invariant to skip their own `MSR`
(`emit_arm64_floating_point.cpp:170-182`). A guest `vmsr fpscr` updates the descriptor at runtime
(`A32SetFpscr` already rewrites it) but left the host register alone, so every arithmetic operation and
every conversion after it kept rounding the *Run-entry* way until the embedder called `SetFpscr` again.
On hardware `vmsr` takes effect for the next instruction. Measured rather than deduced: the corpus's
`fp_rmode` probe sets RMode, divides in double and narrows to float, and Tier J answered with the
round-to-nearest value on the `+inf`, `-inf` and `zero` rows where the SM-X710 did not. The patch writes
the new mode into `FPCR` at the point the descriptor changes; the upper half of the descriptor *is* the
FPCR image, which is what the prelude already relies on when it writes the same `AND` to the register.

**Retire when:** upstream installs `FPCR` where the descriptor changes rather than only at `Run` entry —
or when a guest can be stopped from writing FPSCR mid-run, which is not something an emulator can
decline.

## 0005-thumb32-load-acquire-byte-half-rows.patch

**Why:** the same gap as 0001, one instruction family over. The Thumb decoder table had the
acquire/release *word* rows (`LDA`/`STL`) but none of the byte or halfword forms (`LDAB`/`LDAH`/
`STLB`/`STLH`), while the ARM-state table carries all six (`arm.inc:111-131`). The device's own
bionic reaches `ldab` in `__libc_safe_arc4random_buf` — the AT_RANDOM fallback of the setjmp cookie,
where /dev/urandom is a refused path — and the run stopped there with `UndefinedInstruction` the
moment the auxv fix let libc's constructor get that far (measured on the SM-X710, 2026-10-09).
Note the decoder tables do not consult `ArchVersion`: widening the accepted architecture to v8 was
tried against this wall first and changed nothing, because the missing *rows* were the wall. The
implementations mirror `thumb32_LDA`/`thumb32_STL` with the byte/half sizes and keep
`IR::AccType::ORDERED`, which is the acquire/release semantics the forms exist for. Retire together
with 0001 if the pinned upstream grows one of the two.

**Retire when:** the pinned upstream grows these four rows (compare `thumb32.inc` at re-import).

## 0006-thumb32-store-release-exclusive-stlex-rows.patch

**Why:** the third and last missing member of the same Thumb group. 0001 added the load-acquire-
**exclusive** rows, 0005 the plain acquire/release byte/half rows, and this adds the
store-release-**exclusive** family (`STLEX`/`STLEXB`/`STLEXH`/`STLEXD`) — again present in the
ARM-state table (arm.inc:112-128) and absent from the Thumb one. Measured as the wall immediately
after 0005 cleared `ldab`: libc's `__cxa_guard_release`, which every C++ static initialization in the
image reaches through `__libc_safe_arc4random_buf`'s once-init, spins on `ldrex` + `stlex`
(`e8c4 0fe2`, SM-X710, 2026-10-09). `ORDERED` is the whole difference from `STREX`, per the
LDAEX/STLEX pairing; the doubleword form takes an explicit Rt2 register (`uuuu`), unlike the ARM
encoding's implicit `t + 1`. Retire together with 0001 and 0005 if upstream grows the set.

**Retire when:** the pinned upstream grows these four rows (compare `thumb32.inc` at re-import).

## 0007-ir-block-64-instruction-slab.patch

**Why:** `IR::Block`'s constructor (`ir/basic_block.cpp:25`) hands its instruction pool a fixed slab of
4096 slots, and `sizeof(IR::Inst)` is 104 B, so every block reserved 104 × 4096 = 425,984 B (~416 KiB)
at construction whether it went on to hold ten instructions or four thousand. That number is not an
upstream problem — the JIT emits one block and releases it, inside a code-cache budget — but Tier I
(`rb::exec::InterpExecutor`) caches decoded `IR::Block`s for the life of the executor, so the cost is
paid per *cached* block. It is the reason `kBlockCacheLimit` was 128: 128 × 416 KiB is ~54 MiB already,
and the 8192 it replaced would have reserved ~3.2 GiB. A cache that small is cleared wholesale when
full (`core/exec/interp.cpp:3215`), so an interpreted title whose working set exceeds 128 blocks
re-translates its hot blocks continuously. This patch changes the one constant to 64 slots (~6.7 KiB)
and nothing else. The growth path is untouched and already correct for a smaller initial slab: `Pool`
keeps `initial_pool_size` as `slab_size`, and `Alloc` pushes the current slab onto `slabs` and calls
`AllocateNewSlab` — the same `object_size × slab_size` bytes, malloc'd and freed normally — when
`remaining` reaches zero (`common/memory_pool.cpp:12-42`), so a block longer than 64 instructions pays
additional 64-instruction slabs rather than failing or being truncated. The only cost is a few more
mallocs per long block at translation time. With it, 2048 cached blocks cost ~13 MiB before any block
outgrows one slab, which is what lets `kBlockCacheLimit` rise from 128 to 2048
(`core/include/rb/exec/interp.h`).

**Retire when:** upstream sizes the initial slab per block or grows the pool geometrically (making the
constant's value a non-issue), or when Tier I stops keeping whole `IR::Block`s alive across entries and
the per-block reservation is no longer multiplied by a cache (compare `basic_block.cpp`'s `Block`
constructor at re-import).

## 0008-aot-offline-emission.patch

**Why:** RetroBug's AOT path has a host tool translate a guest's code ahead of time, offline, so the
device never JITs covered code (anything the tool does not translate stays on Tier I). The tool needs the
JIT's own translation and emission pipeline — a copy would drift — but the emission half is unreachable
from outside: `AddressSpace::Emit`/`Link` are protected, and the `EmitConfig`/`FastmemManager` they use
are address-space internals (a protected pure-virtual `GetEmitConfig()` and a protected member).
IR generation needs nothing: `AddressSpace::GenerateIR` is a public pure virtual over a descriptor, is
unchanged by this patch, and is what the tool calls, so it gets the exact `A32::Translate` plus
optimisation pipeline rather than a re-derivation. This patch adds exactly one
public entry point and no logic: `AddressSpace::EmitForAot(IR::Block&, oaknut::CodeGenerator&)`
calls `EmitArm64` with the same `GetEmitConfig()` the JIT builds (`a32_address_space.cpp`), writing into
a caller-owned code generator and returning the `EmittedBlockInfo` relocations for the caller to link.
Nothing in `Emit`, `Link`, `EmitPrelude`, or the emitters changes, so every byte the JIT emits is
unchanged. The tool refuses blocks that bake a host address: the coprocessor callbacks and the vector-FP
fallback emit absolute `MOV`s (`emit_arm64_a32_coprocessor.cpp`,
`emit_arm64_vector_floating_point.cpp:271`) with no relocation record, and those blocks stay on Tier I
rather than being made relocatable here. For the same reason the tool's `UserConfig` disables the page
table and the fastmem pointer: with fastmem on, the memory emitter records a `FastmemPatchInfo` whose
`call_pc` is an absolute host address (`emit_arm64_memory.cpp:585,635`), independent of the page table.

**Retire when:** upstream exposes an offline emission API — IR generation and block emission into a
caller-owned buffer, with relocation records, reachable without an `AddressSpace` code cache or its block
maps (compare `address_space.h`'s `EmitForAot` at re-import).

## 0009-apple-atomic-spin-lock.patch

**Why:** `Dynarmic::SpinLock` emitted its own lock/unlock code into an oaknut `CodeBlock` the first time it
was taken — a runtime `mprotect(RW)` followed by a write into an R|X page. iOS refuses both to a launch
without a JIT grant, and the AOT tier takes that lock through `ExclusiveMonitor::ClearProcessor` on its
first call, so every interpreter-only boot died with SIGBUS at `__init_tcb` before any translated block
ran (the crash report's frames: CrashSignal ← SpinLock::Lock ← ClearProcessor ← AotExecutor::SyncIn;
builds 22–36). On Apple the lock is now an atomic test-and-set with the same mutual exclusion and no
executable memory; elsewhere the generated WFE spin stays, because it is measurably cheaper and Android's
shipping tier is the JIT.

**Retire when:** the pinned upstream gains a non-code-generating lock, or a platform admits code pages to
non-JIT launches (it will not).

## 0010-ios-no-mach-exception-port.patch

**Why:** the first `ExceptionHandler::Register` (every JIT construction) installs a Mach port for
`EXC_BAD_ACCESS` and a message-pump thread. That port takes every bad access in the process; with
page-table fastmem there are no fake-call sites registered, so a fault is answered `KERN_FAILURE` — an
unhandled Mach exception the kernel turns into a silent process death, before RetroBug's SIGSEGV/SIGBUS
handlers can log it. Measured on the iPad (build 37): the Tier J boot died at its first guest call with no
crash block in retrobug.log. On iOS the handler now registers nothing, `SupportsFastmem` is false (which
selects the page-table fastmem path the JIT actually uses) and the callback setter is a no-op, so faults
arrive as ordinary signals and name themselves. macOS keeps the port.

**Retire when:** the vendored backend's page-table fastmem no longer coexists with an unconditional Mach
port, or the port learns to forward unhandled faults to the signal handlers.

## 0011-ios-map-jit-code-block.patch (vendored oaknut)

**Why:** on iOS oaknut's `CodeBlock` mapped its code page `PROT_READ|PROT_EXEC` and emitted through
`mprotect(RW)` → write → `mprotect(RX)`. The kernel accepts the flip, strips the page's code signature,
and kills the process the first time that page executes — an uncatchable SIGKILL, so the Tier J boot died
at its first guest call with no crash report (builds 36–38; `call-setup: __init_tcb` was the last line).
iOS now maps `MAP_JIT | R|W|X` like macOS and toggles `pthread_jit_write_protect_np`, which is the
documented JIT path and fails the `mmap` with EPERM when the launch holds no grant. That failure is also
the honest capability test: mapping a code block, not a successful `mprotect`, is what
`ios_session.cpp` asks before it offers Tier J. An `mmap` failure is now `bad_alloc` instead of a buffer
at `MAP_FAILED`.

**Retire when:** upstream oaknut maps MAP_JIT on iOS and toggles the write-protect itself.

**iOS note:** the public SDK marks `pthread_jit_write_protect_np` unavailable (the arm64 compile lane
caught it), although libsystem exports it and Apple's own frameworks call it. The patch resolves the
symbol with `dlsym` in the iOS branch and keeps the declared call on macOS.

## 0012-mcl-assert-hook.patch (vendored mcl)

**Why:** `rb_aotgen` follows reachable code, and a path that runs off the end of a function into a
literal pool feeds data to Dynarmic's front end or an emitter, which asserts (`ASSERT_FALSE` in
`emit_arm64_*`) and terminates the whole translation — one such block cost the entire library's profile.
mcl now offers `set_assert_hook`; the tool installs a hook that throws, and the emitter catches it per
block and refuses that block (refusal kind `asserted`). No hook is installed by the engine, so an engine
assertion still ends the process exactly as before.

**Retire when:** the tool never follows a computed or fall-through path into data (a full trace-driven
map), or Dynarmic's offline emission gains a per-block "unsupported" answer instead of an assertion.

## 0013-compact-interpreter-blocks.patch

Tier I requests 32 instruction slots per slab when translating A32 and Thumb code.
The default remains 64 slots for JIT translation, inspection and offline emission.
This is an allocation change only. The interpreter accounts for additional slabs
and decoded operands when admitting a block. The repeated streams in
`rb_interp_bench` cover working sets on either side of the cache capacity.

### 0015 — A32 supervisor call tick accounting

Based on [dima-xd/dynarmic 0957e8b](https://github.com/dima-xd/dynarmic/commit/0957e8b460febe592c9cdc2ed02cc9e93b2658f3).
RetroBug halts on SVC and handles it after the run exits. Leave tick accounting to the
exit path and avoid two host callbacks. Revisit if a future SVC callback resumes inline.

## 0016-a32-precompile.patch

**Why:** `rb::exec::BlockHistory` translates blocks a game used in earlier launches before it asks for them.
Adds `UserCallbacks::BlockTranslated` (called as a block is registered) and `Jit::Precompile` (emit, do not run).
