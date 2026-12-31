// SPDX-License-Identifier: GPL-3.0-only
#include "../shared/input/scroll_phase.hpp"
#include "../windows-client/window_launch.hpp"
#include "../windows-client/pan_motion.hpp"
#include <cstdio>
#include <limits>

using wd::desk::PanMotion;
using wd::desk::WindowLaunch;
using Action = WindowLaunch::Action;
#define CHECK(x) do { if(!(x)) {std::fprintf(stderr, "%d: %s\n", __LINE__, #x);return 1;} } while(false)

int main() {
    WindowLaunch launch;
    CHECK(!launch.release(0));
    launch.press(10,11,true);
    CHECK(launch.release(90));
    CHECK(launch.observe(110,10,true,false,false,true)==Action::Wait);
    CHECK(launch.observe(300,10,true,false,false,true)==Action::Wait);
    CHECK(launch.observe(600,12,true,false,false,true)==Action::Wait);
    CHECK(launch.observe(700,12,true,false,false,true)==Action::Move);
    CHECK(launch.observe(702,12,true,false,false,true)==Action::Stop);

    // A profile picker on the TV opens a second top-level window on a different native display.
    launch.press(12,12,false);
    CHECK(launch.release(800));
    CHECK(launch.observe(900,12,true,true,true,false)==Action::Wait);
    CHECK(launch.observe(1300,13,false,false,true,false)==Action::Wait);
    CHECK(launch.observe(1400,14,true,false,true,false)==Action::Wait);
    CHECK(launch.observe(1485,14,true,false,true,false)==Action::Move);
    launch.press(14,14,false);
    CHECK(launch.release(1600));
    CHECK(launch.observe(1610,14,true,true,true,false)==Action::Wait);
    CHECK(launch.observe(1680,14,true,false,true,false)==Action::Wait);
    CHECK(launch.observe(1780,14,true,false,true,false)==Action::Move);

    launch.press(21,21,false);
    CHECK(launch.release(2100));
    CHECK(launch.observe(2200,22,true,false,false,false)==Action::Wait);
    CHECK(launch.observe(2400,22,true,false,false,false)==Action::Wait);
    CHECK(launch.observe(2600,23,true,false,true,false)==Action::Wait);
    CHECK(launch.observe(2650,23,true,true,true,false)==Action::Wait);
    CHECK(launch.observe(2850,23,true,false,true,false)==Action::Wait);
    CHECK(launch.observe(2950,0,false,false,false,false)==Action::Wait);
    CHECK(launch.observe(3250,23,true,false,true,false)==Action::Wait);
    CHECK(launch.observe(5100,23,true,false,true,false)==Action::Stop);

    using wd::desk::ScrollPhase;
    wd::desk::ScrollGesture gesture;
    CHECK(!gesture.accepts(ScrollPhase::Momentum));
    CHECK(gesture.accepts(ScrollPhase::Began));
    CHECK(gesture.accepts(ScrollPhase::Ended));
    CHECK(gesture.accepts(ScrollPhase::Momentum));
    gesture.interrupt();
    CHECK(!gesture.accepts(ScrollPhase::Momentum));
    CHECK(!gesture.accepts(ScrollPhase::Ended));
    CHECK(gesture.accepts(ScrollPhase::Changed));
    CHECK(gesture.accepts(ScrollPhase::Cancelled));
    CHECK(!gesture.accepts(ScrollPhase::Momentum));
    CHECK(gesture.accepts(ScrollPhase::None));
    CHECK(!PanMotion::convert(0,0,8).ms);
    CHECK(!PanMotion::convert(NAN,5,8).ms);
    CHECK(!PanMotion::convert(5,std::numeric_limits<double>::infinity(),8).ms);
    for (int duration=1;duration<=125;++duration) {
        double last = 0;
        for (int speed=1;speed<1200;++speed) {
            const auto displacement = speed*.5;
            const auto p = PanMotion::convert(-.6*displacement,.8*displacement,duration);
            CHECK(p.ms>=2 && p.ms<=100 && p.x<0 && p.y>0);
            const auto length=std::hypot(p.x,p.y);
            CHECK(length>last && length<14000);
            last=length;
            const auto estimate=length*(96./2540.+.0072*length/p.ms);
            CHECK(std::abs(displacement-estimate)<1e-8);
            const auto origin=p.origin();
            CHECK(std::abs(origin.x-162)<1e-8 && std::abs(origin.y+216)<1e-8);
        }
    }
}
