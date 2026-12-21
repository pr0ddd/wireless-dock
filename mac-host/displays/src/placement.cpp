// SPDX-License-Identifier: GPL-3.0-only
#include "placement.hpp"
#include <algorithm>
#include <set>
#include <stdexcept>

namespace wd::detail {
std::vector<Screen> selectVirtual(const Snapshot& now, const std::set<std::string>& allowed) {
    std::vector<Screen> screens;
    for (const auto& [key, screen] : now) {
        if (!allowed.count(key)) continue;
        if (screen.builtin || screen.mirrored)
            throw std::runtime_error("Refusing to use a built-in or mirrored display");
        screens.push_back(screen);
    }
    if (screens.empty() || screens.size() != allowed.size())
        throw std::runtime_error("BetterDisplay virtual screens do not match the active CoreGraphics configuration");
    std::sort(screens.begin(), screens.end(), [](const auto& a, const auto& b) {
        if (a.bounds.origin.x != b.bounds.origin.x) return a.bounds.origin.x < b.bounds.origin.x;
        return a.bounds.origin.y < b.bounds.origin.y;
    });
    for (std::size_t i = 1; i < screens.size(); ++i) {
        if (CGPointEqualToPoint(screens[i - 1].bounds.origin, screens[i].bounds.origin))
            throw std::runtime_error("Virtual screen roles require distinct positions");
    }
    return screens;
}

bool sameTopology(const Snapshot& observed, const Snapshot& expected) {
    if (observed.size() != expected.size()) return false;
    for (const auto& [key, screen] : observed) {
        auto match = expected.find(key);
        if (match == expected.end() || screen.mirrored != match->second.mirrored ||
            !CGSizeEqualToSize(screen.bounds.size, match->second.bounds.size)) return false;
    }
    return true;
}

bool sameLayout(const Snapshot& observed, const Snapshot& expected) {
    if (!sameTopology(observed, expected)) return false;
    for (const auto& [key, screen] : observed) {
        const auto& wanted = expected.at(key);
        if (screen.display != wanted.display || screen.main != wanted.main ||
            !CGPointEqualToPoint(screen.bounds.origin, wanted.bounds.origin)) return false;
    }
    return true;
}

bool onlyLaptopChanged(const Snapshot& observed, const Snapshot& expected) {
    auto external = [](Snapshot screens) {
        for(auto it=screens.begin(); it!=screens.end();) {
            if(it->second.builtin) it=screens.erase(it);
            else ++it;
        }
        return screens;
    };
    const auto now=external(observed), before=external(expected);
    if((now.size()==observed.size())==(before.size()==expected.size()) || !sameTopology(now,before)) return false;
    for(const auto& [key, screen] : now)
        if(screen.display!=before.at(key).display || screen.mirrored) return false;
    return true;
}

Snapshot arrange(const Snapshot& now, const std::vector<ActiveDisplay>& devices) {
    Snapshot result = now;
    std::set<CGDirectDisplayID> managed;
    int right = 0, top = 0;
    for (const auto& active : devices) {
        const auto& s = active.spec;
        auto match = std::find_if(result.begin(), result.end(), [&](const auto& entry) {
            return entry.second.display == active.id;
        });
        if (!managed.insert(active.id).second || match == result.end())
            throw std::runtime_error("Missing or duplicate active display for " + s.role);
        auto& screen = match->second;
        if (screen.bounds.size.width != s.width || screen.bounds.size.height != s.height)
            throw std::runtime_error("Unexpected logical display size for " + s.role);
        screen.bounds.origin = CGPointMake(s.x, s.y);
        screen.main = s.x == 0 && s.y == 0;
        if (s.x + s.width > right) {
            right = s.x + s.width;
            top = s.y;
        }
    }

    // With an open laptop the built-in panel remains the macOS main display.
    // The profile origin denotes the center of the streamed group, not the
    // Quartz origin. Keep the two horizontally centered and touching.
    auto panel = std::find_if(result.begin(),result.end(),[&](const auto& entry){
        return entry.second.builtin && !managed.count(entry.second.display);
    });
    if(panel!=result.end()){
        auto center = std::find_if(devices.begin(),devices.end(),[](const auto& d){
            return d.spec.x==0 && d.spec.y==0;
        });
        if(center==devices.end()) throw std::runtime_error("Missing remote origin");
        const auto size = panel->second.bounds.size;
        auto& spec=center->spec;
        int offsetX = (static_cast<int>(size.width)-spec.width)/2;
        int offsetY = -spec.height;
        if(spec.laptopWidth==size.width && spec.laptopHeight==size.height){
            if(spec.laptopX < -65535 || spec.laptopX > 65535 || spec.laptopY < -65535 || spec.laptopY > 65535)
                throw std::runtime_error("Invalid built-in screen position");
            offsetX=-spec.laptopX;
            offsetY=-spec.laptopY;
        }
        bool adjacent=false;
        const auto original = panel->second.bounds.origin;
        const CGRect primary=CGRectMake(0,0,size.width,size.height);
        for(auto& [key,screen]:result){
            screen.main=screen.builtin;
            if(managed.count(screen.display)){
                screen.bounds.origin.x+=offsetX;
                screen.bounds.origin.y+=offsetY;
                auto r=screen.bounds;
                auto w=std::min(size.width,CGRectGetMaxX(r))-std::max(CGFloat(0),CGRectGetMinX(r));
                auto h=std::min(size.height,CGRectGetMaxY(r))-std::max(CGFloat(0),CGRectGetMinY(r));
                if(CGRectIntersectsRect(primary,r))
                    throw std::runtime_error("Remote layout overlaps the MacBook display");
                adjacent=adjacent || (w==0 && h>0) || (h==0 && w>0);
            }else{
                screen.bounds.origin.x-=original.x;
                screen.bounds.origin.y-=original.y;
            }
        }
        if(!adjacent) throw std::runtime_error("Attach the laptop to a monitor edge");
        // Unrelated external monitors keep their layout unless a streamed
        // display now occupies their space. In that case attach them to the
        // right of the group as a single block and restore them on undock.
        bool collision=false;
        const Screen* first=nullptr;
        for(const auto& [key,other]:result){
            if(managed.count(other.display) || other.builtin) continue;
            if(!first || first->bounds.origin.x>other.bounds.origin.x) first=&other;
            for(const auto& [id,remote]:result)
                if(managed.count(remote.display) && CGRectIntersectsRect(remote.bounds,other.bounds)) collision=true;
        }
        if(collision && first){
            auto dx=right+offsetX-first->bounds.origin.x;
            auto dy=top+offsetY-first->bounds.origin.y;
            for(auto& [key,screen]:result) if(!screen.builtin && !managed.count(screen.display)){
                screen.bounds.origin.x+=dx;
                screen.bounds.origin.y+=dy;
            }
        }
        return result;
    }

    // Clamshell mode has no built-in display. Use the center as fallback.
    // Keep existing screens connected and preserve their relative layout.
    // Join the leftmost physical screen to the right edge of the dock.
    const Screen* leftmost = nullptr;
    for (const auto& [key, screen] : now)
        if (!managed.count(screen.display) && (!leftmost || screen.bounds.origin.x < leftmost->bounds.origin.x))
            leftmost = &screen;
    if (leftmost) {
        for (auto& [key, screen] : result) {
            if (managed.count(screen.display)) continue;
            screen.bounds.origin.x += right - leftmost->bounds.origin.x;
            screen.bounds.origin.y += top - leftmost->bounds.origin.y;
            screen.main = false;
        }
    }
    return result;
}

Snapshot restore(const Snapshot& now, const Snapshot& before) {
    if (!sameTopology(now, before)) throw std::runtime_error("Display topology changed before restore");
    // IDs may be reassigned after a sleep or a hotplug. Only copy placement.
    auto target = now;
    for (auto& [key, screen] : target) {
        screen.bounds.origin = before.at(key).bounds.origin;
        screen.main = before.at(key).main;
    }
    return target;
}
} // namespace wd::detail
