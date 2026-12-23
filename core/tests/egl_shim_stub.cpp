// RetroBug — RetroBug contributors. SPDX-License-Identifier: Apache-2.0
//
// The host test builds unity_bootstrap.cpp to type-check it, and has no EAGL. These stand in for the few
// EglShim members that file calls; nothing in the test reaches them.
#include "egl_shim.h"

namespace rb::platform::ios {

EglShim::EglShim() = default;
EglShim::~EglShim() = default;

EglShim& EglShim::Instance() {
  static EglShim shim;
  return shim;
}

bool EglShim::Begin(std::string* err) {
  *err = "no EAGL on this host";
  return false;
}

bool EglShim::Present(std::string* err) { return Begin(err); }

std::uint32_t EglShim::QuerySurface(void*, void*, std::int32_t, std::int32_t*) { return 0; }

}  // namespace rb::platform::ios
