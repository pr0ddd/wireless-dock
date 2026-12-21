// SPDX-License-Identifier: GPL-3.0-only
#include "input_state.hpp"
#ifdef Q_OS_MACOS
#include "native_event.hpp"
#endif
#include <QCursor>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QMouseEvent>
#include <QWheelEvent>
#include <QWindow>
#include <iostream>
#include <stdexcept>

using namespace wd::input;
using namespace wd::input::detail;

#define CHECK(expression) do { if (!(expression)) throw std::runtime_error(\
   QString("line %1: %2").arg(__LINE__).arg(#expression).toStdString()); } while (false)

namespace {
const QRect left(-1920, 0, 1920, 1080), center(0, 0, 1920, 1080), right(1920, -416, 1080, 1920);

void geometry() {
    CHECK(mapPoint({}, left.size(), left.size(), left, false) == left.topLeft());
    CHECK(mapPoint({1919, 1079}, left.size(), left.size(), left, false) == left.bottomRight());
    CHECK(mapPoint({0, 0}, {720, 1280}, right.size(), right, false) == QPoint(1920, -416));
    CHECK(mapPoint({719, 1279}, {720, 1280}, right.size(), right, false) == QPoint(2999, 1503));
    CHECK(mapPoint({960, 540}, center.size(), {3840, 2160}, center, false) == QPoint(960, 540));
    CHECK(mapPoint({1919, 1079}, center.size(), center.size(), QRect(0, 0, 960, 540), false) == QPoint(959, 539));
    CHECK(!mapPoint({0, 0}, {1920, 1200}, center.size(), center, false));
    CHECK(mapPoint({0, 60}, {1920, 1200}, center.size(), center, false) == QPoint(0, 0));
    CHECK(mapPoint({-50, 1800}, {1920, 1200}, center.size(), center, true) == QPoint(0, 1079));
    CHECK(!mapPoint({}, {}, left.size(), left, true));
    CHECK(!mapPoint({}, left.size(), {}, left, true));
    CHECK(!mapPoint({}, left.size(), left.size(), {}, true));
}

void rotatedGeometry() {
    const QSize native(1920, 1080);
    const auto at = [&](QPointF pixel) { return mapPoint(pixel, native, right.size(), right, false, 90); };
    CHECK(at({1919, 0}) == right.topLeft());
    CHECK(at({1919, 1079}) == right.topRight());
    CHECK(at({0, 0}) == right.bottomLeft());
    CHECK(at({0, 1079}) == right.bottomRight());
    CHECK(at({963, 0}) == QPoint(1920, 540));
    CHECK(at({963, 1}) == QPoint(1921, 540));
    CHECK(at({962, 0}) == QPoint(1920, 541));
    CHECK(!at({-1, 0}));
    CHECK(!mapPoint({}, native, right.size(), right, false, 45));
    CHECK(mapPoint({}, native, right.size(), right, false, 270) == right.topRight());
    CHECK(mapPoint({}, native, center.size(), center, false, 180) == center.bottomRight());
    CHECK(mapPoint({1279, 719}, {1280, 720}, {2160, 3840}, right, false, 90) == right.topRight());
    CHECK(!mapPoint({0, 59}, {1920, 1200}, right.size(), right, false, 90));
    CHECK(mapPoint({1919, 60}, {1920, 1200}, right.size(), right, false, 90) == right.topLeft());
    CHECK(mapPoint({1919, -50}, {1920, 1200}, right.size(), right, true, 90) == right.topLeft());

    // Every physical seam point must have a reversible counterpart. Repeat
    // with an unrelated primary display defining the global origin below us.
    for (QPoint shift : {QPoint(0, 0), QPoint(245, -1080)}) {
        const std::vector<QRect> layout{right.translated(shift), center.translated(shift), left.translated(shift)};
        for (int y = 0; y < 1080; ++y) {
            QPoint from = QPoint(1919, y) + shift;
            auto to = advanceCursor(from, {1, 0}, layout);
            CHECK(to == mapPoint({qreal(1503 - y), 0}, native, right.size(), layout[0], false, 90));
            CHECK(advanceCursor(to, {-1, 0}, layout) == from);
        }
        CHECK(advanceCursor(shift + QPoint(1920, -1), {-32, 0}, layout) == shift + QPoint(1920, -1));
        CHECK(advanceCursor(shift + QPoint(1920, 1080), {-40, 0}, layout) == shift + QPoint(1920, 1080));
        CHECK(advanceCursor(shift + QPoint(1920, -2), {-3, 3}, layout) == shift + QPoint(1919, 1));
        CHECK(advanceCursor(shift + QPoint(-2, 40), {1940, 6}, layout) == shift + QPoint(1938, 46));
        CHECK(advanceCursor(shift + QPoint(1900, 30), {70, -5}, layout) == shift + QPoint(1970, 25));
    }
}

void extendedDesktop() {
    // At 512 points each, 256 tracks span both signed 16-bit boundaries.
    std::vector<QRect> layout;
    for (int i = 0; i < 256; ++i) layout.emplace_back(i * 512 - 65535, 65535, 512, 288);
    const QPoint first(-65535, 65535), last(65535, 65535);
    CHECK(advanceCursor(first, {32767, 0}, layout) == QPoint(-32768, 65535));
    CHECK(advanceCursor(last, {-32767, 0}, layout) == QPoint(32768, 65535));
    State state;
    state.configure(layout, first);
    auto post = [](const Event &, const State &) {};
    auto send = [&](Event event) {
        auto decoded = Event::unpack(event.pack());
        CHECK(decoded.has_value());
        CHECK(state.apply(*decoded, post));
    };
    send({Kind::Button, {}, 0, true});
    send({Kind::Absolute, last});
    CHECK(state.cursor == last && state.dragButton() == 0);
    send({Kind::Relative, {-1024, 0}});
    CHECK(state.cursor == QPoint(64511, 65535) && state.dragButton() == 0);
    send({Kind::Absolute, first});
    send({Kind::Button, {}, 0});
    CHECK(state.cursor == first && state.dragButton() < 0);
    // A lower row can connect two upper monitors. Do not jump the gap directly.
    state.configure({{0,0,100,100}, {100,0,100,100}, {200,0,100,100},
                     {0,-100,100,100}, {200,-100,100,100}}, {99,-20});
    send({Kind::Relative, {150, 0}});
    CHECK(state.cursor == QPoint(99, -20));
    send({Kind::Relative, {0, 20}});
    send({Kind::Relative, {150, 0}});
    send({Kind::Relative, {0, -20}});
    CHECK(state.cursor == QPoint(249, -20));
}

void protocol() {
    const auto packet = Event{Kind::Absolute, {-1, -416}}.pack();
    CHECK(packet.toHex() == "01010000fffffffffffffe60");
    CHECK(Event::unpack(packet)->value == QPoint(-1, -416));
    CHECK(!Event::unpack(packet.left(11)));
    CHECK(!Event::unpack(packet + " "));
    for (int i = 0; i < 4; ++i) {
        auto wrong = packet;
        wrong[i] = char(0xff);
        CHECK(!Event::unpack(wrong));
    }
    CHECK(!Event::unpack(Event{Kind::Button, {}, 5}.pack()));
    CHECK(!Event::unpack(Event{Kind::Relative, {INT_MIN, INT_MAX}}.pack()));
    CHECK(!Event::unpack(Event{Kind::Wheel, {65536, 0}}.pack()));
    CHECK(!Event::unpack(Event{Kind::Key, {}, 0}.pack()));
    CHECK(!Event::unpack(Event{Kind::Reset, {1, 0}}.pack()));
    CHECK(!Event::unpack(Event{Kind::Key, {}, 'A', false, true}.pack()));
    CHECK(macKey('A') == 0 && macKey('C') == 8 && macKey('V') == 9);
    CHECK(macKey(0x5b) == 55 && macKey(0xa2) == 59 && macKey(0xa4) == 58);
    CHECK(macKey(0x25) == 123 && macKey(0x26) == 126);
    CHECK(validShortcut(QKeySequence::fromString("Ctrl+Alt+F12")));
    CHECK(validShortcut(QKeySequence::fromString("Shift+F24")));
    CHECK(!validShortcut(QKeySequence::fromString("Meta+F12")));
    CHECK(!validShortcut(QKeySequence::fromString("Y")));
    CHECK(!validShortcut(QKeySequence::fromString("Ctrl+J, Ctrl+G")));
}

void stateMachine() {
    State s;
    std::vector<Event> events;
    State::Sink sink = [&](Event event, const State &) { events.push_back(event); };
    auto consume = [&](Event e) {
        const auto packet = Event::unpack(e.pack());
        CHECK(packet.has_value());
        return s.apply(*packet, sink);
    };
    CHECK(!consume({Kind::Key, {}, 'C', true}));
    s.configure({left, center, right}, {0, 0});
    CHECK(!consume({Kind::Absolute, {0, -1}}));
    CHECK(!consume({Kind::Absolute, {INT_MIN, INT_MAX}}));
    CHECK(!consume({Kind::Key, {}, 'C', true, true}));
    CHECK(events.empty());
    CHECK(consume({Kind::Absolute, left.topLeft()}));
    CHECK(consume({Kind::Button, {}, 0, true}));
    CHECK(consume({Kind::Absolute, center.topLeft()}));
    CHECK(consume({Kind::Absolute, right.topLeft()}));
    CHECK(s.dragButton() == 0 && s.cursor == right.topLeft());
    CHECK(events.size() == 4 && events.back().value == QPoint(1920, -416));
    CHECK(consume({Kind::Relative, {16000, 16000}}));
    CHECK(s.cursor == right.bottomRight());
    CHECK(consume({Kind::Button, {}, 0}));
    CHECK(consume({Kind::Button, {}, 0}));
    CHECK(events.size() == 6 && s.dragButton() == -1);
    CHECK(consume({Kind::Button, {}, 4, true}));
    CHECK(consume({Kind::Key, {}, 0x5b, true}));
    CHECK(consume({Kind::Key, {}, 'V', true}));
    CHECK(consume({Kind::Key, {}, 'V', true, true}));
    CHECK(consume({Kind::Reset, {}}));
    CHECK(!s.buttons.any() && !s.keys.any());
    CHECK(events.size() == 13 && events[10].code == 4 && events[11].code == 'V' && events[12].code == 0x5b);
    CHECK(consume({Kind::Reset, {}}));
    CHECK(events.size() == 13);
    CHECK(consume({Kind::Absolute, {-1, 10}}));
    CHECK(consume({Kind::Relative, {1, 0}}));
    CHECK(s.cursor == QPoint(0, 10));
    CHECK(consume({Kind::Absolute, {1919, 100}}));
    CHECK(consume({Kind::Relative, {1, 0}}));
    CHECK(s.cursor == QPoint(1920, 100));
    s.configure({center}, {0, 0});
    CHECK(!consume({Kind::Absolute, right.topLeft()}));
}

#ifdef Q_OS_MACOS
void nativeEvents() {
    State s;
    s.configure({left, center, right}, {});
    EventFactory factory;
    // Inspect the objects CoreGraphics built, without posting any of them.
    CGEventRef current = nullptr;
    auto create = [&](Event e) {
        if (current) { CFRelease(current); current = nullptr; }
        CHECK(s.apply(e, [&](const Event &event, const State &state) { current = factory.create(event, state); }));
        CHECK(current != nullptr);
        return CGEventGetType(current);
    };
    CHECK(create({Kind::Button, {}, 0, true}) == kCGEventLeftMouseDown);
    CHECK(create({Kind::Absolute, right.topLeft()}) == kCGEventLeftMouseDragged);
    CHECK(CGEventGetLocation(current).y == -416);
    CHECK(CGEventGetIntegerValueField(current, kCGMouseEventDeltaX) == 1920);
    CHECK(create({Kind::Button, {}, 0}) == kCGEventLeftMouseUp);
    CHECK(create({Kind::Button, {}, 4, true}) == kCGEventOtherMouseDown);
    CHECK(CGEventGetIntegerValueField(current, kCGMouseEventButtonNumber) == 4);
    CHECK(create({Kind::Button, {}, 4}) == kCGEventOtherMouseUp);
    CHECK(create({Kind::Button, {}, 4, true}) == kCGEventOtherMouseDown);
    CHECK(CGEventGetIntegerValueField(current, kCGMouseEventClickState) == 2);
    CHECK(create({Kind::Button, {}, 4}) == kCGEventOtherMouseUp);
    create({Kind::Key, {}, 0x5b, true});
    CHECK(create({Kind::Key, {}, 'C', true}) == kCGEventKeyDown);
    CHECK(CGEventGetIntegerValueField(current, kCGKeyboardEventKeycode) == 8);
    CHECK(CGEventGetFlags(current) & kCGEventFlagMaskCommand);
    CHECK(create({Kind::Key, {}, 'C'}) == kCGEventKeyUp);
    create({Kind::Key, {}, 0x5b});
    CHECK(create({Kind::Wheel, {40, -40}}) == kCGEventScrollWheel);
    CHECK(!(CGEventGetFlags(current) & kCGEventFlagMaskCommand));
    CHECK(CGEventGetIntegerValueField(current, kCGScrollWheelEventPointDeltaAxis1) == -40);
    CHECK(CGEventGetIntegerValueField(current, kCGScrollWheelEventPointDeltaAxis2) == 40);
    CFRelease(current);
}
#endif

#ifndef Q_OS_WIN
// Offscreen Qt events, never operating any system-wide hotkeys or native desktop.
void clientEvents() {
    QWindow a, b, other;
    a.setFlags(Qt::FramelessWindowHint);
    b.setFlags(Qt::FramelessWindowHint);
    a.setGeometry(0, 0, 320, 180);
    b.setGeometry(320, 0, 320, 180);
    a.show();
    b.show();
    a.requestActivate();
    QCoreApplication::processEvents();
    CHECK(QGuiApplication::focusWindow() == &a);
    std::vector<Event> events;
    std::vector<Action> actions;
    bool lost = false;
    Client client([&](const QByteArray &packet) {
        const auto decoded = Event::unpack(packet);
        CHECK(decoded.has_value());
        events.push_back(*decoded);
    }, [&](Action action) { actions.push_back(action); });
    a.setCursor(Qt::BlankCursor);
    b.setCursor(Qt::BlankCursor);
    client.setScreens({{&a, left, left.size()}, {&b, center, center.size()}});
    client.setLocalCursor(false);
    CHECK(a.cursor().shape() == Qt::BlankCursor && b.cursor().shape() == Qt::BlankCursor);
    client.setScreens({{&a, left.translated(204, 1080), left.size()}, {&b, center, center.size()}});
    CHECK(a.cursor().shape() == Qt::BlankCursor && b.cursor().shape() == Qt::BlankCursor);
    client.setScreens({{&a, left, left.size()}, {&b, center, center.size()}});
    client.onFocusLost([&] { lost = true; });
    CHECK(!client.setHotkey(Action::Settings, QKeySequence::fromString("Ctrl+Alt+F12")));
    CHECK(client.setHotkey(Action::Settings, QKeySequence::fromString("Ctrl+Shift+F8")));
    CHECK(client.setHotkeys({"Ctrl+Alt+F11", "Ctrl+Alt+F12", "Ctrl+Alt+F10", "Ctrl+Shift+F8"}));
    CHECK(!client.setHotkeys({"Ctrl+Alt+F11", "Ctrl+Alt+F12", "Ctrl+Alt+F10", "Ctrl+Alt+F10"}));
    client.setRemap({{0x14, 0x5b}});
    client.setActive(true);
    auto mouse = [&](QEvent::Type type, QPointF pos, Qt::MouseButton id) {
        QMouseEvent event(type, pos, pos, pos, id, Qt::LeftButton, Qt::NoModifier);
        QCoreApplication::sendEvent(&a, &event);
    };
    mouse(QEvent::MouseButtonPress, {0, 0}, Qt::LeftButton);
    mouse(QEvent::MouseMove, {320, 0}, Qt::NoButton);
    mouse(QEvent::MouseButtonRelease, {320, 0}, Qt::LeftButton);
    CHECK(events.size() == 4 && events[0].value == left.topLeft() && events[2].value == center.topLeft());
    CHECK(events[1].down && !events[3].down);
    QWheelEvent wheel({}, {}, {}, {120, -120}, Qt::NoButton, Qt::NoModifier, Qt::ScrollUpdate, false);
    QCoreApplication::sendEvent(&a, &wheel);
    CHECK(events.back().kind == Kind::Wheel && events.back().value == QPoint(40, -40));
    QKeyEvent key(QEvent::KeyPress, Qt::Key_CapsLock, Qt::NoModifier);
    QCoreApplication::sendEvent(&a, &key);
    CHECK(events.back().code == 0x5b && events.back().down);
    QKeyEvent shortcut(QEvent::KeyPress, Qt::Key_F8, Qt::ControlModifier | Qt::ShiftModifier);
    QCoreApplication::sendEvent(&a, &shortcut);
    CHECK(actions.size() == 1 && actions[0] == Action::Settings && events.back().kind == Kind::Reset);
    client.setLocalCursor(true);
    client.setScreens({{&a, center, center.size()}, {&b, right, right.size(), 90}});
    CHECK(a.cursor().shape() == Qt::BlankCursor && b.cursor().shape() == Qt::BlankCursor);
    events.clear();
    mouse(QEvent::MouseButtonPress, {319, 0}, Qt::LeftButton);
    mouse(QEvent::MouseMove, {639, 0}, Qt::NoButton);
    mouse(QEvent::MouseMove, {320, 179}, Qt::NoButton);
    mouse(QEvent::MouseButtonRelease, {320, 179}, Qt::LeftButton);
    CHECK(events.size() == 5 && events[0].value == center.topRight());
    CHECK(events[2].value == right.topLeft() && events[3].value == right.bottomRight());
    CHECK(events[1].down && !events[4].down);
    client.setRelative(true);
    mouse(QEvent::MouseMove, {50, 50}, Qt::NoButton);
    mouse(QEvent::MouseMove, {80, 48}, Qt::NoButton);
    CHECK(events.back().kind == Kind::Relative && events.back().value == QPoint(30, -2));
    b.requestActivate();
    QCoreApplication::processEvents();
    CHECK(!lost && events.back().kind == Kind::Relative);
    other.show();
    other.requestActivate();
    QCoreApplication::processEvents();
    QCoreApplication::processEvents();
    CHECK(lost && events.back().kind == Kind::Reset);
    const auto before = events.size();
    mouse(QEvent::MouseButtonPress, {50, 50}, Qt::LeftButton);
    CHECK(events.size() == before);
}
#endif
} // namespace

int main(int argc, char **argv) {
    try {
#ifdef Q_OS_MACOS
        if (argc == 2 && QByteArray(argv[1]) == "--coregraphics") {
            auto source = CGEventSourceCreate(kCGEventSourceStatePrivate);
            if (!source) {
                std::cout << "CoreGraphics event source unavailable without access to WindowServer\n";
                return 77;
            }
            CFRelease(source);
            nativeEvents();
            std::cout << "CoreGraphics objects verified, no events posted\n";
            return 0;
        }
#endif
        geometry();
        rotatedGeometry();
        extendedDesktop();
        protocol();
        stateMachine();
#ifndef Q_OS_WIN
        qputenv("QT_QPA_PLATFORM", "offscreen");
        QGuiApplication app(argc, argv);
        clientEvents();
#else
        Q_UNUSED(argc)
        Q_UNUSED(argv)
#endif
        std::cout << "Wireless Dock input tests passed\n";
        return 0;
    } catch (const std::exception &error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
