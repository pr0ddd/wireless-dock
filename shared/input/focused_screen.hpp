// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QRectF>
#include <vector>

namespace wd::input::detail {

int largestIntersection(QRectF window, const std::vector<QRect> &areas);

} // namespace wd::input::detail
