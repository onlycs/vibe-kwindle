/*
    KWin effect: Hyprland-style window animations, hardcoded to match

        windows / windowsIn : 300ms md3_decel, popin 60%
        windowsOut          : 300ms md3_accel, popin 60%
        fade                : 300ms md3_decel

    Moves/resizes are animated only when the kwindle tiler asks for it (see
    kwindleAnimDeadline in tiler.cpp), so manual drags and resizes stay 1:1
    like Hyprland's animate_mouse_windowdragging / animate_manual_resizes.

    SPDX-License-Identifier: MPL-2.0
*/

#pragma once

#include <effect/effect.h>
#include <effect/effectwindow.h>
#include <effect/timeline.h>
#include <scene/item.h>
#include <scene/windowitem.h>

#include <QMarginsF>
#include <QRectF>

#ifndef KWINDLE_PAINT_RETURNS_BOOL
#define KWINDLE_PAINT_RETURNS_BOOL 0
#endif

#include <unordered_map>
#include <unordered_set>

namespace KWin
{

class KwindleAnimEffect : public Effect
{
    Q_OBJECT

public:
    KwindleAnimEffect();
    ~KwindleAnimEffect() override;

    void prePaintWindow(RenderView *view, EffectWindow *w, WindowPrePaintData &data) override;
#if KWINDLE_PAINT_RETURNS_BOOL
    bool
#else
    void
#endif
    paintWindow(const RenderTarget &renderTarget, const RenderViewport &viewport, EffectWindow *w, int mask, const Region &deviceRegion, WindowPaintData &data) override;
    void postPaintScreen() override;
    bool isActive() const override;
    int requestedEffectChainPosition() const override;

    static bool supported();

private:
    enum class Kind {
        Open,
        Close,
        Move,
    };

    struct Animation
    {
        Kind kind = Kind::Move;
        TimeLine timeLine;
        bool waiting = false; // open animation waiting for the tiler to place the window
        qint64 waitDeadline = 0;
        QRectF from;
        QRectF to;
        EffectWindowDeletedRef deletedRef;
        ItemEffect itemEffect;
    };

    void manage(EffectWindow *w);
    void windowAdded(EffectWindow *w);
    void windowClosed(EffectWindow *w);
    void frameGeometryChanged(EffectWindow *w, const RectF &oldGeometry);

    bool isAnimatedWindow(EffectWindow *w) const;
    QRectF currentRect(EffectWindow *w, const Animation &anim) const;
    void start(Animation &anim, Kind kind);

    // During manual resizes the tiler sets kwindleTarget faster than clients
    // redraw. Like Hyprland, draw each such window at its target box
    // (stretching the old buffer) until the client commits the new size.
    bool eventFilter(QObject *watched, QEvent *event) override;
    bool isStretching(EffectWindow *w) const;
    // Where the buffer should be (target + the window's usual buffer/frame
    // margins, e.g. client-side shadows) vs. where it is.
    bool stretchRects(EffectWindow *w, QRectF &expected, QRectF &actual) const;
    void learnMargins(EffectWindow *w);

    std::unordered_map<EffectWindow *, Animation> m_animations;
    std::unordered_map<QObject *, EffectWindow *> m_effectWindows;
    std::unordered_set<EffectWindow *> m_stretching;
    std::unordered_map<EffectWindow *, QMarginsF> m_margins;
};

} // namespace KWin
