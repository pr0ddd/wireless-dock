// SPDX-License-Identifier: GPL-3.0-only
#pragma once
#include <memory>
class QMenu;
class QString;
namespace wd {
class Host;
namespace ui { class Panel; }
class Workspace {
    struct Impl;
    std::unique_ptr<Impl> d;
public:
    Workspace(Host&,ui::Panel&,QMenu&);
    ~Workspace();
    QString focusStatus() const;
    QString motionStatus();
};
}
