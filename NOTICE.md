RetroBug
Copyright 2026 RetroBug contributors

This product includes software developed at third parties, as follows. Full license texts are retained
in-place inside each vendored tree and summarised in `external/PROVENANCE.md`.

================================================================================
Armbat
Copyright 2026 dima-xd
Apache License, Version 2.0 (see LICENSE)
https://github.com/dima-xd/armbat/tree/53563f09e9f17d3e811c451cff447f457d5fe191
Adapted the uniform precision fallback from runtime/src/hle/guest_gles.cpp for RetroBug's
Android and iOS graphics bridges. Guest name-array validation follows the same design.
Asset descriptor failure handling follows runtime/src/hle/guest_android.cpp.
The PVRTC decoder in core/gfx/pvrtc.cpp and core/include/rb/gfx/pvrtc.h is adapted from
runtime/src/hle/guest_pvrtc.cpp and runtime/include/armbat/pvrtc.h at Apache-2.0 revision
https://github.com/dima-xd/armbat/tree/778ad695ed43ddfeb0bfaf15800af554d93d57a6
The decoder retains the Imagination Technologies Ltd. permission notice in its source.


================================================================================
Vendored source (external/)
================================================================================

dynarmic — 0BSD
  Copyright (C) 2017 merryhime <git@mary.rs>
  Imported from https://github.com/azahar-emu/dynarmic @ e77b1ba0b7da7cbe93021b01a663acfe7c4dd516
  Located at: external/dynarmic

oaknut — MIT
  Copyright (c) 2022 merryhime <https://mary.rs>
  Imported as a submodule of dynarmic @ 94c726ce0338b054eb8cb5ea91de8fe6c19f4392
  Located at: external/dynarmic/externals/oaknut

xbyak — BSD-3-Clause ("modified new BSD license")
  Copyright (c) 2007-2021 herumi
  Located at: external/dynarmic/externals/xbyak

biscuit — MIT; mcl — MIT; robin-map — MIT; Zydis — MIT; Zycore — MIT
  Copyright their respective authors, as stated in each licence file
  Located at: external/dynarmic/externals/{biscuit,mcl,robin-map,zydis,zycore}

{fmt} — MIT
  Copyright (c) 2012-present, Victor Zverovich and {fmt} contributors
  Located at: external/dynarmic/externals/fmt

Catch2 — Boost Software License 1.0
  Copyright the CATCH2 contributors
  Used in tests only; not linked into distributed binaries.
  Located at: external/dynarmic/externals/catch

================================================================================
Components planned but not yet vendored — attribution obligations attach when they land
================================================================================

* AArch32 bionic / libc++ / libnativehelper build outputs (guest system libraries): AOSP, BSD-3-Clause and
  Apache-2.0-with-LLVM-exception respectively. See `docs/research/06` §6. AOSP-derived code carries NetBSD-,
  FreeBSD-, and fdlibm-derived components with their own notices; those must be retained per file, not just
  per-repository.
* ANGLE / SwANGLE (SwiftShader) / MoltenVK for the graphics executors: BSD-3-Clause, Apache-2.0,
  Apache-2.0 respectively.

================================================================================
Image assets
================================================================================

The Android robot — Creative Commons Attribution 3.0
  Copyright Google LLC. Created and shared by Google, used according to the terms described in the
  Creative Commons 3.0 Attribution License: https://creativecommons.org/licenses/by/3.0/
  Located at: file_0000000033448211bbdb620eed523634.png (source), android/res/mipmap-*/ic_launcher.png
  (the densities `tools/make_launcher_icon.ps1` generates from it, which is what the launcher APK packages)

  The attribution above is a condition of the licence, so it travels with the asset rather than being a
  courtesy. Note what the mark is *not*: the Android robot is the platform's mascot, not a RetroBug mark,
  and its use here implies no affiliation with, or endorsement by, Google.

================================================================================
Excluded deliberately, and why
================================================================================

* QEMU and Unicorn Engine (GPL-2.0) and binutils libopcodes (GPL-3.0) are studied for design, never linked,
  and never redistributed here. `qemu-arm` may be invoked as a separate process as a test oracle, which
  keeps it outside the combined work.
* Arm's Machine Readable Architecture data and ASL-to-SystemC artefacts are not used to generate anything
  shipped, because their licence forbids redistribution of derived material and contains an anti-patent-
  analysis clause. Instruction semantics are implemented from the ARM Architecture Reference Manual.
