// SPDX-License-Identifier: GPL-3.0-only
#pragma once

namespace wd::desk {
enum class ScrollPhase { None=0, Began=1, Changed=2, Ended=3, Cancelled=4, Momentum=5, MomentumEnd=6 };
}
