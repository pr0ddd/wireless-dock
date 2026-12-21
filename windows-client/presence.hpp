// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <QtGlobal>
namespace wd {
// An explicit confirmation is always needed for a newly detected host.
// User input, including a refusal, consumes the offer for this visit.
struct Presence {
    bool nearby=false;
    qint64 lastSeen=0;
    bool seen(qint64 nowMs) {
        bool announce=!nearby;
        nearby=true;
        lastSeen=nowMs;
        return announce;
    }
    bool expire(qint64 nowMs) {
        if(!nearby || nowMs-lastSeen<20000) return false;
        nearby=false;
        return true;
    }
};
}
