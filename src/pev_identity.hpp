// SPDX-License-Identifier: GPL-3.0-or-later
#pragma once
// Who made this binary and where its source is, kept in a read-only PE section of its own
// (.pevinfo) so any PE viewer can read it.
#include "version.h"

#define PEV_BANNER "ViceMon by PEVsufferer - https://github.com/PEVsufferer/ViceMon"

namespace pev {

inline constexpr char kBanner[] = PEV_BANNER;

#pragma section(".pevinfo", read)
__declspec(allocate(".pevinfo")) inline const char kIdentity[] =
    "Project: ViceMon\n"
    "Version: " VICEMON_VERSION_STRING "\n"
    "Author: PEVsufferer\n"
    "Repository: https://github.com/PEVsufferer/ViceMon\n"
    "License: GPL-3.0\n";

// Called at startup: a volatile read the optimizer must keep, so /O2 and /OPT:REF keep kIdentity.
inline char AnchorIdentity() noexcept {
    return *static_cast<const volatile char*>(kIdentity);
}

}  // namespace pev
