/*
    KWin plugin: Hyprland-style dwindle tiling.

    SPDX-License-Identifier: MPL-2.0
*/

#pragma once

#include "tree.h"

#include <input.h>
#include <plugin.h>

#include <QElapsedTimer>
#include <QHash>
#include <QPair>
#include <QTimer>
#include <QPointer>
#include <QRegularExpression>

#include <memory>

class QAction;

namespace KWin
{
class Effect;
class LogicalOutput;
class VirtualDesktop;
class Window;
}

namespace Kwindle
{

class Tiler : public KWin::Plugin, public KWin::InputEventFilter
{
    Q_OBJECT

public:
    Tiler();
    ~Tiler() override;

    bool pointerButton(KWin::PointerButtonEvent *event) override;
    bool pointerMotion(KWin::PointerMotionEvent *event) override;

private:
    struct WindowState
    {
        bool floating = false;
        QSizeF floatSize; // Hyprland's lastFloatingSize
        Tree *tree = nullptr; // set while tiled
        bool originalNoBorder = false;
        bool keptAbove = false; // we set keep-above because it floats
        QList<QMetaObject::Connection> connections;

        // Float rules are re-checked while the app settles its class/title
        // right after mapping, unless the user already toggled it.
        qint64 managedAt = 0;
        bool userToggled = false;

        // Re-send the tile size when a client commits something else
        // (bounded, so clients with a larger minimum size don't loop).
        QRectF enforcedTarget;
        int enforceAttempts = 0;
    };

    enum class DragMode {
        None,
        Move,
        Resize,
    };

    struct Drag
    {
        DragMode mode = DragMode::None;
        Qt::MouseButton button = Qt::NoButton;
        QPointer<KWin::Window> window;
        QPointF beginCursor;
        QPointF lastCursor;
        QRectF beginGeometry;
        QPointF hotspot;
        unsigned corner = CornerNone;
        bool draggingTiled = false;
        QSizeF originalFloatSize;
    };

    using TreeKey = QPair<KWin::LogicalOutput *, KWin::VirtualDesktop *>;

    void loadConfig();
    void manage(KWin::Window *w);
    void unmanage(KWin::Window *w);

    bool isManageable(KWin::Window *w) const;
    bool startsFloating(KWin::Window *w) const;

    Tree *treeFor(KWin::Window *w);
    QRectF workAreaFor(const TreeKey &key) const;

    // Returns false if the window had to float instead.
    bool tile(KWin::Window *w, bool animate);
    void untile(KWin::Window *w, bool animate);
    void retileIfMoved(KWin::Window *w);
    void relayout(Tree *tree, bool animate);
    void relayoutAll(bool animate);
    void place(KWin::Window *w, const QRectF &box, const QRectF &area, bool animate);
    void setFloatingGeometry(KWin::Window *w, const QRectF &around);

    void setFloating(KWin::Window *w, bool floating);
    void toggleFloating();
    void recheckRules(KWin::Window *w);
    void refuseMaximize(KWin::Window *w);
    void enforceTileSize(KWin::Window *w);

    void beginDrag(KWin::Window *w, DragMode mode, Qt::MouseButton button, const QPointF &cursor);
    void updateDrag(const QPointF &cursor);
    void applyResize();
    void endDrag();

    QHash<KWin::Window *, WindowState> m_windows;
    QHash<TreeKey, std::shared_ptr<Tree>> m_trees;
    Drag m_drag;

    // Resizes are applied at most once per output frame (Hyprland does the
    // same); motion in between is accumulated here.
    QTimer *m_resizeTimer = nullptr;
    QElapsedTimer m_lastResizeApply;
    QPointF m_pendingResizeCursor;
    QPointF m_pendingResizeTick;

    QAction *m_toggleFloatAction = nullptr;

    // KWin only shows a custom cursor while an effect has grabbed the mouse,
    // so drags grab it with this placeholder (our filter runs before the
    // effects filter, so the grab never receives events itself).
    std::unique_ptr<KWin::Effect> m_cursorGrab;
    void setDragCursor(Qt::CursorShape shape);
    void clearDragCursor();

    // [Kwindle] in kwinrc
    int m_gapsIn = 3;
    int m_gapsOut = 6;
    QRegularExpression m_floatClasses;
    QRegularExpression m_floatTitles;
    QRegularExpression m_floatWindows; // matched against "<class> <title>"
};

} // namespace Kwindle
