// SPDX-License-Identifier: GPL-3.0-only
#include "drop_summary.hpp"
#include <cstdio>

#define CHECK(expr) do { if(!(expr)){std::fprintf(stderr,"drop counter check failed at %d\n",__LINE__);return 1;} } while(false)

int main() {
    using namespace wd::diagnostics;
    const QJsonObject start{{"preEncode", 2}, {"encoder", 0}, {"handoff", 5}, {"sendQueue", 1}, {"keyWait", 0}};
    const QJsonObject end{{"preEncode", 4}, {"encoder", 1}, {"handoff", 5}, {"sendQueue", 2}, {"keyWait", 3}};
    const auto changes = interval(end,start);
    CHECK(changes.size() == 5 && changes["preEncode"] == 2 && changes["encoder"] == 1);
    CHECK(changes["handoff"] == 0 && changes["sendQueue"] == 1 && changes["keyWait"] == 3);
    CHECK(breakdown(end,start).contains("send queue 2 (+1)"));
    CHECK(breakdown(end,start).contains("VideoToolbox 1 (+1)"));
    CHECK(count(1033,1024) == "1033 (+9)" && count(2,1033) == "2 (+2)");
    CHECK(interval(start,end)["preEncode"] == 2);
    CHECK(breakdown({},start).isEmpty() && interval({},start).isEmpty());
    CHECK(breakdown({{"queue",3},{"wait",0},{"replace",2},{"recover",0}}, {}) ==
          "decode queue 3 (+3)  ·  replaced 2 (+2)");
    return 0;
}
