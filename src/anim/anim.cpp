/*
    SPDX-License-Identifier: MPL-2.0
*/

#include "anim.h"

#include <effect/effecthandler.h>
#include <window.h>

#include <QDateTime>
#include <QEasingCurve>

#include <cmath>

using namespace std::chrono_literals;

namespace KWin
{

static constexpr std::chrono::milliseconds s_duration = 300ms; // Hyprland speed 3
static constexpr qreal s_popin = 0.6; // popin 60%
static constexpr qint64 s_openWaitMs = 250;

static QEasingCurve bezier(qreal x1, qreal y1, qreal x2, qreal y2)
{
    QEasingCurve curve(QEasingCurve::BezierSpline);
    curve.addCubicBezierSegment(QPointF(x1, y1), QPointF(x2, y2), QPointF(1, 1));
    return curve;
}

static const QEasingCurve &md3Decel()
{
    static const QEasingCurve c = bezier(0.05, 0.7, 0.1, 1.0);
    return c;
}

static const QEasingCurve &md3Accel()
{
    static const QEasingCurve c = bezier(0.3, 0.0, 0.8, 0.15);
    return c;
}

static QRectF toQ(const RectF &r)
{
    return QRectF(r.x(), r.y(), r.width(), r.height());
}

static bool near(const QRectF &a, const QRectF &b)
{
    return std::abs(a.x() - b.x()) < 1 && std::abs(a.y() - b.y()) < 1 && std::abs(a.width() - b.width()) < 1 && std::abs(a.height() - b.height()) < 1;
}

static QRectF lerp(const QRectF &a, const QRectF &b, qreal t)
{
    return QRectF(a.x() + (b.x() - a.x()) * t,
                  a.y() + (b.y() - a.y()) * t,
                  a.width() + (b.width() - a.width()) * t,
                  a.height() + (b.height() - a.height()) * t);
}

KwindleAnimEffect::KwindleAnimEffect()
{
    connect(effects, &EffectsHandler::windowAdded, this, &KwindleAnimEffect::windowAdded);
    connect(effects, &EffectsHandler::windowClosed, this, &KwindleAnimEffect::windowClosed);
    connect(effects, &EffectsHandler::windowDeleted, this, [this](EffectWindow *w) {
        m_margins.erase(w);
        if (m_animations.erase(w) + m_stretching.erase(w) > 0) {
            effects->addRepaintFull();
        }
        std::erase_if(m_effectWindows, [w](const auto &entry) {
            return entry.second == w;
        });
    });

    const auto stacking = effects->stackingOrder();
    for (EffectWindow *w : stacking) {
        manage(w);
    }
}

KwindleAnimEffect::~KwindleAnimEffect() = default;

bool KwindleAnimEffect::supported()
{
    return effects->animationsSupported();
}

int KwindleAnimEffect::requestedEffectChainPosition() const
{
    return 50;
}

bool KwindleAnimEffect::isActive() const
{
    return !m_animations.empty() || !m_stretching.empty();
}

bool KwindleAnimEffect::isStretching(EffectWindow *w) const
{
    if (m_animations.contains(w)) {
        return false; // animations already control where it's drawn
    }
    Window *window = w->window();
    if (!window || w->isDeleted() || w->isFullScreen()) {
        return false;
    }
    if (QDateTime::currentMSecsSinceEpoch() > window->property("kwindleStretchUntil").toLongLong()) {
        return false;
    }
    QRectF expected, actual;
    return stretchRects(w, expected, actual) && !near(expected, actual);
}

bool KwindleAnimEffect::stretchRects(EffectWindow *w, QRectF &expected, QRectF &actual) const
{
    Window *window = w->window();
    const QRectF target = window ? window->property("kwindleTarget").toRectF() : QRectF();
    if (!target.isValid()) {
        return false;
    }
    // Compare buffers, not frames: some clients (Firefox/Zen) ack a new size
    // and update their window geometry before redrawing, so the frame already
    // matches while the old, smaller buffer is still what's on screen.
    const auto it = m_margins.find(w);
    const QMarginsF margins = it != m_margins.end() ? it->second : QMarginsF();
    expected = target.marginsAdded(margins);
    actual = toQ(w->bufferGeometry());
    return actual.width() >= 1 && actual.height() >= 1;
}

void KwindleAnimEffect::learnMargins(EffectWindow *w)
{
    const QRectF frame = toQ(w->frameGeometry());
    const QRectF buffer = toQ(w->bufferGeometry());
    if (frame.isEmpty() || buffer.isEmpty()) {
        return;
    }
    m_margins[w] = QMarginsF(frame.left() - buffer.left(), frame.top() - buffer.top(),
                             buffer.right() - frame.right(), buffer.bottom() - frame.bottom());
}

bool KwindleAnimEffect::eventFilter(QObject *watched, QEvent *event)
{
    if (event->type() == QEvent::DynamicPropertyChange
        && static_cast<QDynamicPropertyChangeEvent *>(event)->propertyName() == "kwindleTarget") {
        auto it = m_effectWindows.find(watched);
        if (it != m_effectWindows.end() && isStretching(it->second)) {
            m_stretching.insert(it->second);
            effects->addRepaintFull();
        }
    }
    return Effect::eventFilter(watched, event);
}

bool KwindleAnimEffect::isAnimatedWindow(EffectWindow *w) const
{
    if (w->isPopupWindow() || w->isSpecialWindow() || w->isOutline() || w->isLockScreen()) {
        return false;
    }
    if (w->isX11Client() && !w->isManaged()) {
        return false;
    }
    const QString cls = w->windowClass();
    if (cls.startsWith(QLatin1StringView("plasmashell")) || cls.startsWith(QLatin1StringView("ksmserver")) || cls.startsWith(QLatin1StringView("ksplashqml"))) {
        return false;
    }
    return w->isNormalWindow() || w->isDialog();
}

void KwindleAnimEffect::manage(EffectWindow *w)
{
    learnMargins(w);
    connect(w, &EffectWindow::windowFrameGeometryChanged, this, &KwindleAnimEffect::frameGeometryChanged);
    if (Window *window = w->window(); window && !m_effectWindows.contains(window)) {
        m_effectWindows[window] = w;
        window->installEventFilter(this);
    }
}

void KwindleAnimEffect::start(Animation &anim, Kind kind)
{
    anim.kind = kind;
    anim.timeLine.reset();
    anim.timeLine.setDirection(TimeLine::Forward);
    anim.timeLine.setDuration(s_duration);
    anim.timeLine.setEasingCurve(kind == Kind::Close ? md3Accel() : md3Decel());
}

void KwindleAnimEffect::windowAdded(EffectWindow *w)
{
    manage(w);

    if (effects->activeFullScreenEffect() || !isAnimatedWindow(w) || !w->isVisible()) {
        return;
    }
    if (w->data(WindowAddedGrabRole).value<void *>()) {
        return;
    }
    w->setData(WindowAddedGrabRole, QVariant::fromValue(static_cast<void *>(this)));

    Animation &anim = m_animations[w];
    start(anim, Kind::Open);
    // Don't show the window until the tiler has had a chance to place it;
    // decided on first paint (see prePaintWindow).
    anim.waiting = true;
    anim.waitDeadline = QDateTime::currentMSecsSinceEpoch() + s_openWaitMs;
    anim.itemEffect = ItemEffect(w->windowItem());
    effects->addRepaintFull();
}

void KwindleAnimEffect::windowClosed(EffectWindow *w)
{
    if (effects->activeFullScreenEffect() || !isAnimatedWindow(w) || !w->isVisible() || w->skipsCloseAnimation()
        || w->data(WindowClosedGrabRole).value<void *>()) {
        m_animations.erase(w);
        return;
    }
    w->setData(WindowClosedGrabRole, QVariant::fromValue(static_cast<void *>(this)));

    Animation &anim = m_animations[w];
    anim.waiting = false;
    start(anim, Kind::Close);
    anim.deletedRef = EffectWindowDeletedRef(w);
    anim.itemEffect = ItemEffect(w->windowItem());
    effects->addRepaintFull();
}

QRectF KwindleAnimEffect::currentRect(EffectWindow *w, const Animation &anim) const
{
    if (anim.kind != Kind::Move) {
        return toQ(w->frameGeometry());
    }
    return lerp(anim.from, anim.to, anim.timeLine.value());
}

void KwindleAnimEffect::frameGeometryChanged(EffectWindow *w, const RectF &oldGeometry)
{
    auto it = m_animations.find(w);
    if (it != m_animations.end() && it->second.kind != Kind::Move) {
        return; // open/close animations follow the window on their own
    }

    Window *window = w->window();
    const qint64 deadline = window ? window->property("kwindleAnimDeadline").toLongLong() : 0;
    const bool wanted = QDateTime::currentMSecsSinceEpoch() <= deadline;

    if (!wanted || w->isUserMove() || w->isUserResize() || w->isFullScreen() || !isAnimatedWindow(w) || effects->activeFullScreenEffect()) {
        if (it != m_animations.end()) {
            m_animations.erase(it);
            effects->addRepaintFull(); // clear what the cancelled animation drew
        }
        return;
    }

    const QRectF target = toQ(w->frameGeometry());
    const QRectF from = it != m_animations.end() ? currentRect(w, it->second) : toQ(oldGeometry);
    if (near(from, target) || from.isEmpty()) {
        return;
    }

    Animation &anim = m_animations[w];
    start(anim, Kind::Move);
    anim.from = from;
    anim.to = target;
    effects->addRepaintFull();
}

void KwindleAnimEffect::prePaintWindow(RenderView *view, EffectWindow *w, WindowPrePaintData &data)
{
    auto it = m_animations.find(w);
    if (it != m_animations.end()) {
        Animation &anim = it->second;
        if (anim.waiting) {
            Window *window = w->window();
            const QRectF target = window ? window->property("kwindleTarget").toRectF() : QRectF();
            const bool pending = target.isValid() && !near(target, toQ(w->frameGeometry()));
            if (!pending || QDateTime::currentMSecsSinceEpoch() > anim.waitDeadline) {
                anim.waiting = false;
                start(anim, Kind::Open);
            }
        }
        if (!anim.waiting) {
            anim.timeLine.advance(view);
        }
        data.setTransformed();
    } else if (m_stretching.contains(w)) {
        if (isStretching(w)) {
            data.setTransformed();
        } else {
            m_stretching.erase(w);
            effects->addRepaintFull(); // drop the last stretched frame
        }
    } else if (Window *window = w->window();
               window && QDateTime::currentMSecsSinceEpoch() > window->property("kwindleStretchUntil").toLongLong()) {
        // Settled: remember how this window's buffer sits around its frame.
        learnMargins(w);
    }

    effects->prePaintWindow(view, w, data);
}

#if KWINDLE_PAINT_RETURNS_BOOL
bool
#else
void
#endif
KwindleAnimEffect::paintWindow(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data)
{
    auto it = m_animations.find(w);
    if (it != m_animations.end()) {
        const Animation &anim = it->second;
        const qreal t = anim.timeLine.value();

        switch (anim.kind) {
        case Kind::Open:
        case Kind::Close: {
            if (anim.waiting) {
                data.multiplyOpacity(0.0);
                break;
            }
            const qreal p = anim.kind == Kind::Open ? t : 1.0 - t;
            const qreal s = s_popin + (1.0 - s_popin) * p;
            data.setXScale(data.xScale() * s);
            data.setYScale(data.yScale() * s);
            data.translate((1.0 - s) * w->width() / 2.0, (1.0 - s) * w->height() / 2.0);
            data.multiplyOpacity(p);
            break;
        }
        case Kind::Move: {
            const QRectF actual = toQ(w->frameGeometry());
            if (actual.width() < 1 || actual.height() < 1) {
                break;
            }
            const QRectF cur = lerp(anim.from, anim.to, t);
            data.setXScale(data.xScale() * cur.width() / actual.width());
            data.setYScale(data.yScale() * cur.height() / actual.height());
            data.translate(cur.x() - actual.x(), cur.y() - actual.y());
            break;
        }
        }
    } else if (QRectF expected, actual; m_stretching.contains(w) && stretchRects(w, expected, actual)) {
        // Draw the current buffer where the tiler's box (plus the window's
        // usual margins) says it should be. Scaling pivots on the frame's
        // top-left, so solve for the translation that lands the buffer there.
        const QPointF origin = toQ(w->frameGeometry()).topLeft();
        const qreal sx = expected.width() / actual.width();
        const qreal sy = expected.height() / actual.height();
        data.setXScale(data.xScale() * sx);
        data.setYScale(data.yScale() * sy);
        data.translate(expected.x() - origin.x() - (actual.x() - origin.x()) * sx,
                       expected.y() - origin.y() - (actual.y() - origin.y()) * sy);
    }

#if KWINDLE_PAINT_RETURNS_BOOL
    return effects->paintWindow(renderTarget, viewport, w, mask, deviceRegion, data);
#else
    effects->paintWindow(renderTarget, viewport, w, mask, deviceRegion, data);
#endif
}

void KwindleAnimEffect::postPaintScreen()
{
    // Animated and stretched windows are drawn outside their real geometry
    // (a shrinking window starts out bigger than where it ends up), so a
    // per-window repaint leaves stale pixels behind: ghost copies that stay
    // until something else redraws there. Repaint the whole screen while
    // anything is in flight, including one clean frame after it finishes.
    if (!m_animations.empty() || !m_stretching.empty()) {
        effects->addRepaintFull();
    }

    for (auto it = m_animations.begin(); it != m_animations.end();) {
        if (!it->second.waiting && it->second.timeLine.done()) {
            if (it->second.kind == Kind::Open) {
                it->first->setData(WindowAddedGrabRole, QVariant());
            }
            it = m_animations.erase(it);
        } else {
            ++it;
        }
    }

    effects->postPaintScreen();
}

} // namespace KWin
