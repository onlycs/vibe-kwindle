// SPDX-License-Identifier: GPL-2.0-or-later
#include "xdgtiled.h"

#include <wayland/xdgshell.h>
#include <xdgshellwindow.h>

#include <QTimer>

#include <cstring>

namespace
{

// KWin keeps the pending xdg states and the configure timer private, and
// doesn't export XdgToplevelWindow's symbols to plugins. An explicit template
// instantiation may name private members, so this hands out member pointers
// to them; using a member pointer only needs the class layout from the header.
template<typename Tag, typename Tag::type Member>
struct Expose {
    friend typename Tag::type get(Tag)
    {
        return Member;
    }
};

struct NextStates {
    using type = KWin::XdgToplevelInterface::States KWin::XdgToplevelWindow::*;
    friend type get(NextStates);
};
template struct Expose<NextStates, &KWin::XdgToplevelWindow::m_nextStates>;

struct ConfigureTimer {
    using type = QTimer *KWin::XdgSurfaceWindow::*;
    friend type get(ConfigureTimer);
};
template struct Expose<ConfigureTimer, &KWin::XdgSurfaceWindow::m_configureTimer>;

constexpr KWin::XdgToplevelInterface::States s_tiledStates = KWin::XdgToplevelInterface::State::TiledLeft
    | KWin::XdgToplevelInterface::State::TiledRight | KWin::XdgToplevelInterface::State::TiledTop
    | KWin::XdgToplevelInterface::State::TiledBottom;

}

namespace Kwindle
{

void setXdgTiled(KWin::Window *w, bool tiled)
{
    // No exported metaobject to qobject_cast with; compare the class name.
    if (!w || w->isDeleted() || std::strcmp(w->metaObject()->className(), "KWin::XdgToplevelWindow") != 0) {
        return;
    }
    auto *toplevel = static_cast<KWin::XdgToplevelWindow *>(w);
    auto &states = toplevel->*get(NextStates{});
    const auto wanted = tiled ? (states | s_tiledStates) : (states & ~s_tiledStates);
    if (wanted == states) {
        return;
    }
    states = wanted;
    // What XdgSurfaceWindow::scheduleConfigure() does.
    (static_cast<KWin::XdgSurfaceWindow *>(toplevel)->*get(ConfigureTimer{}))->start();
}

}
