/*
    SPDX-License-Identifier: MPL-2.0
*/

#include "tiler.h"
#include "xdgtiled.h"

#include <core/output.h>
#include <cursor.h>
#include <effect/effect.h>
#include <effect/effecthandler.h>
#include <effect/globals.h>
#include <input_event.h>
#include <pointer_input.h>
#include <virtualdesktops.h>
#include <window.h>
#include <workspace.h>

#include <KConfigGroup>
#include <KGlobalAccel>
#include <KSharedConfig>

#include <QAction>
#include <QDateTime>
#include <QLoggingCategory>

#include <algorithm>
#include <cmath>

Q_LOGGING_CATEGORY(KWIN_KWINDLE, "kwin_kwindle", QtWarningMsg)

namespace Kwindle
{

// Window properties read by the kwindleanim effect.
//   kwindleAnimDeadline (qint64 ms since epoch): animate geometry changes
//     that land before this time. Layout changes set it, drags don't, which
//     matches animate_manual_resizes = false / animate_mouse_windowdragging = false.
//   kwindleTarget (QRectF): where a freshly opened window is about to be
//     placed, so the open animation can wait for it instead of popping in
//     at KWin's initial placement.
static constexpr qint64 s_animWindowMs = 500;
static constexpr qint64 s_stretchWindowMs = 300; // how long a stretched buffer may stand in for a slow client
static constexpr double s_dragFloatScale = 0.8489; // Hyprland's magic number

static Handle handle(KWin::Window *w)
{
    return static_cast<Handle>(w);
}

static KWin::Window *window(Handle h)
{
    return const_cast<KWin::Window *>(static_cast<const KWin::Window *>(h));
}

static QRectF toQ(const KWin::RectF &r)
{
    return QRectF(r.x(), r.y(), r.width(), r.height());
}

static bool sticks(double a, double b)
{
    return std::abs(a - b) < 2;
}

static void markAnimated(KWin::Window *w, bool animate)
{
    w->setProperty("kwindleAnimDeadline", animate ? QDateTime::currentMSecsSinceEpoch() + s_animWindowMs : qint64(0));
}

Tiler::Tiler()
    // Ahead of the effects filter: during a drag we hold a mouse grab for the
    // cursor shape, and that filter would otherwise swallow the events.
    : KWin::InputEventFilter(KWin::InputFilterOrder::TabBox)
    , m_cursorGrab(std::make_unique<KWin::Effect>())
{
    loadConfig();

    m_toggleFloatAction = new QAction(this);
    m_toggleFloatAction->setProperty("componentName", QStringLiteral("kwin"));
    m_toggleFloatAction->setObjectName(QStringLiteral("KwindleToggleFloat"));
    m_toggleFloatAction->setText(QStringLiteral("Kwindle: Toggle Floating"));
    KGlobalAccel::setGlobalShortcut(m_toggleFloatAction, QList<QKeySequence>{QKeySequence(Qt::META | Qt::Key_W)});
    connect(m_toggleFloatAction, &QAction::triggered, this, &Tiler::toggleFloating);

    m_resizeTimer = new QTimer(this);
    m_resizeTimer->setSingleShot(true);
    connect(m_resizeTimer, &QTimer::timeout, this, &Tiler::applyResize);

    KWin::Workspace *ws = KWin::workspace();
    connect(ws, &KWin::Workspace::windowAdded, this, &Tiler::manage);
    connect(ws, &KWin::Workspace::windowRemoved, this, &Tiler::unmanage);
    connect(ws, &KWin::Workspace::outputsChanged, this, [this] {
        relayoutAll(false);
    });
    connect(ws, &KWin::Workspace::geometryChanged, this, [this] {
        relayoutAll(false);
    });
    connect(ws, &KWin::Workspace::configChanged, this, [this] {
        loadConfig();
        relayoutAll(true);
    });

    const auto windows = ws->windows();
    for (KWin::Window *w : windows) {
        manage(w);
    }

    KWin::input()->installInputEventFilter(this);
}

Tiler::~Tiler()
{
    clearDragCursor();
    if (KWin::input()) {
        KWin::input()->uninstallInputEventFilter(this);
    }
    for (auto it = m_windows.begin(); it != m_windows.end(); ++it) {
        for (const auto &c : std::as_const(it->connections)) {
            disconnect(c);
        }
        if (it.key()->userCanSetNoBorder()) {
            it.key()->setNoBorder(it->originalNoBorder);
        }
        if (it->keptAbove) {
            it.key()->setKeepAbove(false);
        }
        setXdgTiled(it.key(), false);
    }
}

void Tiler::loadConfig()
{
    KSharedConfig::Ptr config = KSharedConfig::openConfig(QStringLiteral("kwinrc"));
    config->reparseConfiguration();
    const KConfigGroup group = config->group(QStringLiteral("Kwindle"));

    m_gapsIn = group.readEntry("GapsIn", 3);
    m_gapsOut = group.readEntry("GapsOut", 6);

    // Empty patterns must match nothing, not everything.
    const QString classes = group.readEntry("FloatClasses", QString());
    const QString titles = group.readEntry("FloatTitles", QString());
    const QString windows = group.readEntry("FloatWindows", QString());
    m_floatClasses = QRegularExpression(classes.isEmpty() ? QStringLiteral("(?!)") : classes);
    m_floatTitles = QRegularExpression(titles.isEmpty() ? QStringLiteral("(?!)") : titles);
    m_floatWindows = QRegularExpression(windows.isEmpty() ? QStringLiteral("(?!)") : windows);
    if (!m_floatClasses.isValid()) {
        qCWarning(KWIN_KWINDLE) << "invalid FloatClasses regex:" << m_floatClasses.errorString();
    }
    if (!m_floatTitles.isValid()) {
        qCWarning(KWIN_KWINDLE) << "invalid FloatTitles regex:" << m_floatTitles.errorString();
    }
    if (!m_floatWindows.isValid()) {
        qCWarning(KWIN_KWINDLE) << "invalid FloatWindows regex:" << m_floatWindows.errorString();
    }
}

bool Tiler::isManageable(KWin::Window *w) const
{
    if (!w || w->isDeleted() || !w->isClient() || w->isSpecialWindow() || w->isPopupWindow()) {
        return false;
    }
    if (!w->isNormalWindow() && !w->isDialog()) {
        return false;
    }
    static const QStringList shellClasses{
        QStringLiteral("plasmashell"),
        QStringLiteral("org.kde.plasmashell"),
        QStringLiteral("krunner"),
        QStringLiteral("org.kde.krunner"),
        QStringLiteral("ksmserver-logout-greeter"),
        QStringLiteral("org.kde.ksmserver-logout-greeter"),
        QStringLiteral("ksplashqml"),
    };
    return !shellClasses.contains(w->resourceClass());
}

bool Tiler::startsFloating(KWin::Window *w) const
{
    if (w->isDialog() || w->isTransient() || w->isModal() || !w->isResizable() || w->isOnAllDesktops()) {
        return true;
    }
    const QSizeF minSize = w->minSize();
    const QSizeF maxSize = w->maxSize();
    if (!minSize.isEmpty() && minSize == maxSize) {
        return true;
    }
    return m_floatClasses.match(w->resourceClass()).hasMatch() || m_floatTitles.match(w->caption()).hasMatch()
        || m_floatWindows.match(w->resourceClass() + QLatin1Char(' ') + w->caption()).hasMatch();
}

void Tiler::manage(KWin::Window *w)
{
    if (m_windows.contains(w) || !isManageable(w)) {
        return;
    }

    // Apps that restore a "maximized" state (Zen, KDE apps) come back windowed:
    // the maximize lands after our placement otherwise and covers the tile.
    if (w->maximizeMode() != KWin::MaximizeRestore) {
        w->setMaximize(false, false);
    }

    WindowState &state = m_windows[w];
    state.managedAt = QDateTime::currentMSecsSinceEpoch();
    state.floatSize = toQ(w->moveResizeGeometry()).size();
    state.originalNoBorder = w->noBorder();
    if (w->userCanSetNoBorder()) {
        w->setNoBorder(true);
    }

    state.connections << connect(w, &KWin::Window::windowClassChanged, this, [this, w] {
        recheckRules(w);
    });
    state.connections << connect(w, &KWin::Window::captionChanged, this, [this, w] {
        recheckRules(w);
    });
    state.connections << connect(w, &KWin::Window::maximizedChanged, this, [this, w] {
        refuseMaximize(w);
    });
    state.connections << connect(w, &KWin::Window::frameGeometryChanged, this, [this, w] {
        enforceTileSize(w);
    });

    state.connections << connect(w, &KWin::Window::closed, this, [this, w] {
        unmanage(w);
    });
    state.connections << connect(w, &KWin::Window::minimizedChanged, this, [this, w] {
        auto it = m_windows.find(w);
        if (it == m_windows.end() || it->floating) {
            return;
        }
        if (w->isMinimized()) {
            untile(w, true);
        } else if (!it->tree) {
            tile(w, true);
        }
    });
    state.connections << connect(w, &KWin::Window::desktopsChanged, this, [this, w] {
        retileIfMoved(w);
    });
    state.connections << connect(w, &KWin::Window::outputChanged, this, [this, w] {
        retileIfMoved(w);
    });
    state.connections << connect(w, &KWin::Window::fullScreenChanged, this, [this, w] {
        auto it = m_windows.find(w);
        if (it != m_windows.end() && it->tree) {
            relayout(it->tree, true);
        }
    });

    const bool floating = startsFloating(w);
    qCDebug(KWIN_KWINDLE) << "manage" << w->resourceClass() << w->caption() << (floating ? "floating" : "tiled");

    if (floating) {
        setFloating(w, true);
        return;
    }
    if (!w->isMinimized()) {
        tile(w, true);
    }
}

void Tiler::setFloating(KWin::Window *w, bool floating)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end()) {
        return;
    }
    it->floating = floating;
    // Like Hyprland, floating windows always sit above tiled ones: keep-above
    // puts them in KWin's Above layer, while an active fullscreen window
    // (Active layer) still covers everything.
    if (floating && !it->keptAbove && !w->keepAbove()) {
        it->keptAbove = true;
        w->setKeepAbove(true);
    } else if (!floating && it->keptAbove) {
        it->keptAbove = false;
        w->setKeepAbove(false);
    }
    // Tell the client it's tiled so it takes the tile size as given.
    setXdgTiled(w, !floating);
}

void Tiler::recheckRules(KWin::Window *w)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end() || it->userToggled || !it->tree || m_drag.window == w) {
        return;
    }
    // Only while the app is still settling right after it opened.
    if (QDateTime::currentMSecsSinceEpoch() - it->managedAt > 2000) {
        return;
    }
    if (!startsFloating(w)) {
        return;
    }
    qCDebug(KWIN_KWINDLE) << "late float rule match" << w->resourceClass() << w->caption();
    const QRectF area = toQ(KWin::workspace()->clientArea(KWin::MaximizeArea, w));
    untile(w, true);
    it = m_windows.find(w);
    setFloating(w, true);
    setFloatingGeometry(w, area);
    KWin::workspace()->raiseWindow(w);
}

void Tiler::refuseMaximize(KWin::Window *w)
{
    if (w->maximizeMode() == KWin::MaximizeRestore) {
        return;
    }
    // Hyprland's layouts don't do maximize (Super+G is fullscreen), so put
    // managed windows straight back. Deferred: we're inside KWin's maximize.
    QTimer::singleShot(0, this, [this, w] {
        auto it = m_windows.find(w);
        if (it == m_windows.end() || w->isDeleted() || w->maximizeMode() == KWin::MaximizeRestore) {
            return;
        }
        w->setMaximize(false, false);
        if (it->tree) {
            relayout(it->tree, true);
        } else {
            setFloatingGeometry(w, toQ(KWin::workspace()->clientArea(KWin::MaximizeArea, w)));
        }
    });
}

void Tiler::enforceTileSize(KWin::Window *w)
{
    auto it = m_windows.find(w);
    // Not mid-drag: resizes then intentionally run ahead of what clients
    // have committed, and re-sending would only add configures.
    if (it == m_windows.end() || !it->tree || m_drag.mode != DragMode::None || w->isFullScreen() || w->isInteractiveMove() || w->isInteractiveResize()) {
        return;
    }
    const QRectF target = w->property("kwindleTarget").toRectF();
    if (!target.isValid()) {
        return;
    }
    if (target != it->enforcedTarget) {
        it->enforcedTarget = target;
        it->enforceAttempts = 0;
    }
    const QRectF frame = toQ(w->frameGeometry());
    const QRectF pending = toQ(w->moveResizeGeometry());
    const auto near = [](const QRectF &a, const QRectF &b) {
        return std::abs(a.x() - b.x()) < 1 && std::abs(a.y() - b.y()) < 1 && std::abs(a.width() - b.width()) < 1 && std::abs(a.height() - b.height()) < 1;
    };
    // Still waiting on a configure we sent, or already right.
    if (near(frame, target) || (near(pending, target) && !near(frame, pending))) {
        return;
    }
    if (it->enforceAttempts >= 3) {
        return; // e.g. min size bigger than the tile: let the app win
    }
    ++it->enforceAttempts;
    QTimer::singleShot(0, this, [this, w, target] {
        if (!m_windows.contains(w) || w->isDeleted() || w->isFullScreen()) {
            return;
        }
        if (w->maximizeMode() != KWin::MaximizeRestore) {
            w->setMaximize(false, false);
        }
        w->moveResize(KWin::RectF(target));
    });
}

void Tiler::unmanage(KWin::Window *w)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end()) {
        return;
    }
    if (m_drag.window == w) {
        clearDragCursor();
        m_drag = {};
    }
    untile(w, true);
    for (const auto &c : std::as_const(it->connections)) {
        disconnect(c);
    }
    m_windows.erase(it);
}

Tree *Tiler::treeFor(KWin::Window *w)
{
    KWin::LogicalOutput *output = w->output();
    const auto desktops = w->desktops();
    if (!output || desktops.size() != 1) {
        return nullptr;
    }
    const TreeKey key{output, desktops.first()};
    auto &tree = m_trees[key];
    if (!tree) {
        tree = std::make_shared<Tree>();
        tree->setWorkArea(workAreaFor(key));
    }
    return tree.get();
}

QRectF Tiler::workAreaFor(const TreeKey &key) const
{
    return toQ(KWin::workspace()->clientArea(KWin::MaximizeArea, key.first));
}

bool Tiler::tile(KWin::Window *w, bool animate)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end()) {
        return false;
    }
    if (it->tree) {
        return true;
    }

    Tree *tree = treeFor(w);
    if (!tree) {
        setFloating(w, true);
        return false;
    }
    for (const auto &[key, t] : m_trees.asKeyValueRange()) {
        if (t.get() == tree) {
            tree->setWorkArea(workAreaFor(key));
        }
    }

    const QPointF cursor = KWin::Cursors::self()->mouse()->pos();

    // use_active_for_splits = true: split the focused tiled window if it is
    // in this tree, otherwise the tiled window closest to the cursor.
    KWin::Window *active = KWin::workspace()->activeWindow();
    Handle openingOn = nullptr;
    if (active && active != w && tree->contains(handle(active)) && !active->isFullScreen()) {
        openingOn = handle(active);
    } else if (Node *n = tree->closest(cursor, handle(w))) {
        openingOn = n->window;
    }

    // Windows that can't grow to fill the slot float instead.
    const QSizeF slot = tree->predictedSlot(openingOn);
    const QSizeF maxSize = w->maxSize();
    if (maxSize.width() < slot.width() || maxSize.height() < slot.height()) {
        setFloating(w, true);
        return false;
    }

    tree->insert(handle(w), openingOn, cursor);
    it->tree = tree;
    setFloating(w, false);

    if (w->userCanSetNoBorder()) {
        w->setNoBorder(true);
    }

    relayout(tree, animate);
    return true;
}

void Tiler::untile(KWin::Window *w, bool animate)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end() || !it->tree) {
        return;
    }
    Tree *tree = it->tree;
    it->tree = nullptr;
    tree->remove(handle(w));
    relayout(tree, animate);
}

void Tiler::retileIfMoved(KWin::Window *w)
{
    if (m_drag.window == w) {
        return;
    }
    auto it = m_windows.find(w);
    if (it == m_windows.end() || !it->tree) {
        return;
    }
    if (it->tree == treeFor(w)) {
        return;
    }
    untile(w, true);
    if (!tile(w, true)) {
        // e.g. pinned to all desktops: Hyprland only pins floating windows.
        it = m_windows.find(w);
        if (it != m_windows.end()) {
            setFloating(w, true);
        }
    }
}

void Tiler::relayout(Tree *tree, bool animate)
{
    for (const auto &[key, t] : m_trees.asKeyValueRange()) {
        if (t.get() == tree) {
            tree->setWorkArea(workAreaFor(key));
            break;
        }
    }
    tree->recalc();

    const auto leaves = tree->leaves();

    // Hyprland stops laying out a workspace while something is fullscreen.
    for (Node *n : leaves) {
        if (window(n->window)->isFullScreen()) {
            return;
        }
    }

    for (Node *n : leaves) {
        place(window(n->window), n->box, tree->workArea(), animate);
    }
}

void Tiler::relayoutAll(bool animate)
{
    for (const auto &[key, t] : m_trees.asKeyValueRange()) {
        relayout(t.get(), animate);
    }
}

void Tiler::place(KWin::Window *w, const QRectF &box, const QRectF &area, bool animate)
{
    if (w->isFullScreen() || w->isDeleted()) {
        return;
    }

    // gaps_out against the monitor edge, gaps_in between windows.
    const double left = box.left() + (sticks(box.left(), area.left()) ? m_gapsOut : m_gapsIn);
    const double top = box.top() + (sticks(box.top(), area.top()) ? m_gapsOut : m_gapsIn);
    const double right = box.right() - (sticks(box.right(), area.right()) ? m_gapsOut : m_gapsIn);
    const double bottom = box.bottom() - (sticks(box.bottom(), area.bottom()) ? m_gapsOut : m_gapsIn);

    const QRectF rect(QPointF(std::round(left), std::round(top)), QPointF(std::round(right), std::round(bottom)));
    if (!rect.isValid()) {
        return;
    }

    if (w->maximizeMode() != KWin::MaximizeRestore) {
        w->setMaximize(false, false);
    }

    // Manual layout changes (drag-resize) get drawn at the new box right away
    // by the kwindleanim effect, stretching the old buffer until the client
    // redraws. Must be set before kwindleTarget, which is what the effect
    // watches.
    w->setProperty("kwindleStretchUntil", animate ? qint64(0) : QDateTime::currentMSecsSinceEpoch() + s_stretchWindowMs);
    w->setProperty("kwindleTarget", rect);
    if (toQ(w->moveResizeGeometry()) == rect) {
        return;
    }
    markAnimated(w, animate);
    w->moveResize(KWin::RectF(rect));
}

void Tiler::setFloatingGeometry(KWin::Window *w, const QRectF &around)
{
    auto it = m_windows.find(w);
    if (it == m_windows.end()) {
        return;
    }
    const QRectF area = toQ(KWin::workspace()->clientArea(KWin::MaximizeArea, w));
    QSizeF size = it->floatSize;
    if (size.isEmpty()) {
        size = around.size() * s_dragFloatScale;
    }
    size = size.boundedTo(area.size());
    QRectF rect(QPointF(), size);
    rect.moveCenter(around.center());
    // keep it on screen
    rect.moveLeft(std::clamp(rect.left(), area.left(), std::max(area.left(), area.right() - rect.width())));
    rect.moveTop(std::clamp(rect.top(), area.top(), std::max(area.top(), area.bottom() - rect.height())));

    w->setProperty("kwindleTarget", QRectF());
    markAnimated(w, true);
    w->moveResize(KWin::RectF(QRectF(rect.topLeft().toPoint(), rect.size().toSize())));
}

void Tiler::toggleFloating()
{
    KWin::Window *w = KWin::workspace()->activeWindow();
    auto it = m_windows.find(w);
    if (it == m_windows.end() || w->isFullScreen()) {
        return;
    }
    it->userToggled = true;

    if (it->tree) {
        const QRectF old = toQ(w->frameGeometry());
        untile(w, true);
        it = m_windows.find(w);
        setFloating(w, true);
        setFloatingGeometry(w, old);
        KWin::workspace()->raiseWindow(w);
    } else {
        it->floatSize = toQ(w->frameGeometry()).size();
        setFloating(w, false);
        if (!tile(w, true)) {
            setFloating(w, true);
        }
    }
}

bool Tiler::pointerButton(KWin::PointerButtonEvent *event)
{
    if (m_drag.mode != DragMode::None) {
        if (event->button == m_drag.button && event->state == KWin::PointerButtonState::Released) {
            endDrag();
        }
        return true; // nothing else gets clicks mid-drag
    }

    if (event->state != KWin::PointerButtonState::Pressed || event->modifiersRelevantForShortcuts != Qt::MetaModifier) {
        return false;
    }
    // We sit ahead of the effects filter now; leave Overview, the desktop
    // grid etc. alone when they own the mouse.
    if (KWin::effects && (KWin::effects->isMouseInterception() || KWin::effects->activeFullScreenEffect())) {
        return false;
    }

    DragMode mode;
    if (event->button == Qt::LeftButton) {
        mode = DragMode::Move;
    } else if (event->button == Qt::RightButton) {
        mode = DragMode::Resize;
    } else {
        return false;
    }

    KWin::Window *w = KWin::input()->findToplevel(event->position);
    if (!w || !w->isClient() || w->isSpecialWindow() || w->isDesktop() || w->isDock()) {
        return false;
    }
    if (mode == DragMode::Move && !w->isMovable()) {
        return false;
    }

    if (w->isFullScreen()) {
        // Hyprland drops out of fullscreen when you grab a fullscreen window.
        w->setFullScreen(false);
        return true;
    }

    beginDrag(w, mode, event->button, event->position);
    return true;
}

bool Tiler::pointerMotion(KWin::PointerMotionEvent *event)
{
    if (m_drag.mode == DragMode::None) {
        return false;
    }
    updateDrag(event->position);
    return true;
}

void Tiler::beginDrag(KWin::Window *w, DragMode mode, Qt::MouseButton button, const QPointF &cursor)
{
    m_drag = {};
    m_drag.mode = mode;
    m_drag.button = button;
    m_drag.window = w;
    m_drag.beginCursor = cursor;
    m_drag.lastCursor = cursor;

    KWin::workspace()->activateWindow(w);
    KWin::workspace()->raiseWindow(w);

    m_pendingResizeTick = {};
    m_lastResizeApply.invalidate();

    QRectF geometry = toQ(w->moveResizeGeometry());
    auto it = m_windows.find(w);
    const bool tiled = it != m_windows.end() && it->tree;
    if (it != m_windows.end()) {
        it->userToggled = true; // the user placed it; stop re-checking rules
    }

    if (mode == DragMode::Move && tiled) {
        // Lift the window out of the tree: it floats under the cursor at
        // ~85% of its tile size, keeping the same relative grab point.
        m_drag.draggingTiled = true;
        m_drag.originalFloatSize = it->floatSize;

        QPointF rel((cursor.x() - geometry.x()) / std::max(1.0, geometry.width()),
                    (cursor.y() - geometry.y()) / std::max(1.0, geometry.height()));
        rel = QPointF(std::clamp(rel.x(), 0.0, 1.0), std::clamp(rel.y(), 0.0, 1.0));

        const QSizeF minSize = w->minSize();
        QSizeF size(std::floor(geometry.width() * s_dragFloatScale), std::floor(geometry.height() * s_dragFloatScale));
        size = size.expandedTo(minSize);

        untile(w, true);

        m_drag.hotspot = QPointF(rel.x() * size.width(), rel.y() * size.height());
        geometry = QRectF((cursor - m_drag.hotspot).toPoint(), size);
        w->setProperty("kwindleTarget", QRectF());
        markAnimated(w, false);
        w->moveResize(KWin::RectF(geometry));
        KWin::workspace()->raiseWindow(w);
    } else {
        m_drag.hotspot = cursor - geometry.topLeft();
    }
    m_drag.beginGeometry = geometry;

    if (mode == DragMode::Resize) {
        // Grabbed corner = the quadrant the cursor is in. For tiled windows
        // Tree::resize() flips edges that sit on the monitor border.
        const QPointF c = geometry.center();
        if (cursor.x() < c.x()) {
            m_drag.corner = cursor.y() < c.y() ? CornerTopLeft : CornerBottomLeft;
        } else {
            m_drag.corner = cursor.y() < c.y() ? CornerTopRight : CornerBottomRight;
        }
        const bool fdiag = m_drag.corner == CornerTopLeft || m_drag.corner == CornerBottomRight;
        setDragCursor(fdiag ? Qt::SizeFDiagCursor : Qt::SizeBDiagCursor);
    } else {
        setDragCursor(Qt::ClosedHandCursor);
    }
}

void Tiler::updateDrag(const QPointF &cursor)
{
    KWin::Window *w = m_drag.window;
    if (!w || w->isDeleted()) {
        clearDragCursor();
        m_drag = {};
        return;
    }

    const QPointF tick = cursor - m_drag.lastCursor;
    if (std::abs(tick.x()) < 1 && std::abs(tick.y()) < 1) {
        return;
    }
    m_drag.lastCursor = cursor;

    auto it = m_windows.find(w);
    const bool tiled = it != m_windows.end() && it->tree;

    if (m_drag.mode == DragMode::Move) {
        const QSizeF size = toQ(w->moveResizeGeometry()).size();
        markAnimated(w, false);
        w->moveResize(KWin::RectF(QRectF((cursor - m_drag.hotspot).toPoint(), size)));
        return;
    }

    Q_UNUSED(tiled);

    // Resize: apply at most once per output frame. Every apply sends a
    // configure to each affected client; doing it per mouse event (often
    // 1000 Hz) leaves clients drawing stale sizes, which shows as tearing.
    m_pendingResizeCursor = cursor;
    m_pendingResizeTick += tick;
    if (m_resizeTimer->isActive()) {
        return;
    }
    const KWin::LogicalOutput *output = w->output();
    const qint64 frameMs = output && output->refreshRate() > 0 ? std::max<qint64>(1, 1000000 / output->refreshRate()) : 16;
    const qint64 elapsed = m_lastResizeApply.isValid() ? m_lastResizeApply.elapsed() : frameMs;
    if (elapsed >= frameMs) {
        applyResize();
    } else {
        m_resizeTimer->start(int(frameMs - elapsed));
    }
}

void Tiler::applyResize()
{
    KWin::Window *w = m_drag.window;
    if (m_drag.mode != DragMode::Resize || !w || w->isDeleted()) {
        m_pendingResizeTick = {};
        return;
    }
    m_lastResizeApply.restart();

    const QPointF cursor = m_pendingResizeCursor;
    const QPointF tick = m_pendingResizeTick;
    m_pendingResizeTick = {};

    auto it = m_windows.find(w);
    if (it != m_windows.end() && it->tree) {
        it->tree->resize(handle(w), tick, m_drag.corner);
        relayout(it->tree, false);
        return;
    }

    // Floating resize from the grabbed corner.
    const QPointF delta = cursor - m_drag.beginCursor;
    const QRectF begin = m_drag.beginGeometry;
    QSizeF size = begin.size();
    QPointF pos = begin.topLeft();

    if (edgeRight(m_drag.corner)) {
        size.rwidth() += delta.x();
    } else if (edgeLeft(m_drag.corner)) {
        size.rwidth() -= delta.x();
    }
    if (edgeBottom(m_drag.corner)) {
        size.rheight() += delta.y();
    } else if (edgeTop(m_drag.corner)) {
        size.rheight() -= delta.y();
    }

    const QSizeF minSize = w->minSize().expandedTo(QSizeF(20, 20));
    size = size.expandedTo(minSize).boundedTo(w->maxSize());

    if (edgeLeft(m_drag.corner)) {
        pos.rx() += begin.width() - size.width();
    }
    if (edgeTop(m_drag.corner)) {
        pos.ry() += begin.height() - size.height();
    }

    markAnimated(w, false);
    w->moveResize(KWin::RectF(QRectF(pos.toPoint(), size.toSize())));
}

void Tiler::setDragCursor(Qt::CursorShape shape)
{
    if (KWin::effects) {
        KWin::effects->startMouseInterception(m_cursorGrab.get(), shape);
    }
}

void Tiler::clearDragCursor()
{
    if (KWin::effects) {
        KWin::effects->stopMouseInterception(m_cursorGrab.get());
    }
}

void Tiler::endDrag()
{
    clearDragCursor();

    // Land the last bit of motion before letting go.
    if (m_resizeTimer->isActive() || !m_pendingResizeTick.isNull()) {
        m_resizeTimer->stop();
        applyResize();
    }

    const Drag drag = m_drag;
    m_drag = {};

    KWin::Window *w = drag.window;
    if (!w || w->isDeleted()) {
        return;
    }

    auto it = m_windows.find(w);
    if (it != m_windows.end()) {
        if (drag.mode == DragMode::Move && drag.draggingTiled) {
            // Drop back into whichever tree is under the window now, next to
            // the tile closest to the cursor, on the half the cursor is in.
            if (!tile(w, true)) {
                setFloating(w, true);
            }
            m_windows[w].floatSize = drag.originalFloatSize;
        } else if (drag.mode == DragMode::Resize && !it->tree) {
            it->floatSize = toQ(w->moveResizeGeometry()).size();
        }
    }

    KWin::workspace()->activateWindow(w);
}

} // namespace Kwindle
