// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include "native_pointer.hpp"
#include "workspace.hpp"
#include <QSet>
#include <algorithm>
#include <utility>

namespace wd::desk {
class NativeInput final {
public:
    bool dragging() const { return !buttons.isEmpty(); }
    bool pressed(int button) const { return buttons.contains(button); }

    void release(bool interactive) {
        if (interactive) {
            for (int button : std::as_const(buttons)) sendButton(button, false);
            for (int key : std::as_const(keys)) sendKey(key, false);
        }
        buttons.clear();
        keys.clear();
    }

    bool key(QScreen* screen, int vk, bool down) {
        if (vk < 8 || vk > 222) return false;
        if (down ? !canType(screen, vk) : !keys.contains(vk)) return true;
        if (!sendKey(vk, down)) return false;
        if (down) keys.insert(vk);
        else keys.remove(vk);
        return true;
    }

    bool button(int code, bool down) {
        if (!sendButton(code, down)) return false;
        if (down) buttons.insert(code);
        else buttons.remove(code);
        return true;
    }

    static bool wheel(int horizontal, int vertical) {
        return (!horizontal || mouse(MOUSEEVENTF_HWHEEL, std::clamp(horizontal, -2400, 2400))) &&
               (!vertical || mouse(MOUSEEVENTF_WHEEL, std::clamp(vertical, -2400, 2400)));
    }

private:
    bool canType(QScreen* screen, int vk) const {
        const auto foreground = GetForegroundWindow();
        RECT bounds{};
        if (!foreground || !GetWindowRect(foreground, &bounds)) return false;
        const bool shortcut = windowShortcut(vk, keys.contains(VK_MENU), keys.contains(VK_LWIN),
                                             keys.contains(VK_SHIFT), keys.contains(VK_CONTROL));
        const QRect rect(bounds.left, bounds.top, bounds.right-bounds.left, bounds.bottom-bounds.top);
        if (!shortcut && !NativePointer::physical(screen).intersects(rect)) return false;
        DWORD pid = 0;
        if (!GetWindowThreadProcessId(foreground, &pid)) return false;
        // Never move the stream covering the application.
        return pid != GetCurrentProcessId() || (shortcut && vk != VK_LEFT && vk != VK_RIGHT);
    }

    static bool sendKey(int vk, bool down) {
        INPUT e{};
        e.type = INPUT_KEYBOARD;
        e.ki.wVk = WORD(vk);
        e.ki.dwFlags = down ? 0 : KEYEVENTF_KEYUP;
        if ((vk >= VK_PRIOR && vk <= VK_DELETE) || vk == VK_LWIN || vk == VK_RWIN ||
            vk == VK_RCONTROL || vk == VK_RMENU || vk == VK_DIVIDE) e.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
        return SendInput(1, &e, sizeof(e)) == 1;
    }

    static bool mouse(DWORD flags, int data) {
        INPUT e{};
        e.type = INPUT_MOUSE;
        e.mi.dwFlags = flags;
        e.mi.mouseData = DWORD(data);
        return SendInput(1, &e, sizeof(e)) == 1;
    }

    static bool sendButton(int index, bool down) {
        constexpr DWORD flags[][2] = {
            {MOUSEEVENTF_LEFTUP, MOUSEEVENTF_LEFTDOWN}, {MOUSEEVENTF_RIGHTUP, MOUSEEVENTF_RIGHTDOWN},
            {MOUSEEVENTF_MIDDLEUP, MOUSEEVENTF_MIDDLEDOWN}, {MOUSEEVENTF_XUP, MOUSEEVENTF_XDOWN},
            {MOUSEEVENTF_XUP, MOUSEEVENTF_XDOWN}
        };
        return index >= 0 && index < 5 && mouse(flags[index][down], index < 3 ? 0 : index-2);
    }

    QSet<int> keys, buttons;
};
}
