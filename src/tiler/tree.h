/*
    Dwindle layout tree, ported from Hyprland's DwindleAlgorithm
    (src/layout/algorithm/tiled/dwindle) with the options this setup uses:

        preserve_split = true, smart_split = false, smart_resizing = true,
        use_active_for_splits = true, force_split = 0 (follow mouse),
        split_width_multiplier = 1, default_split_ratio = 1, split_bias = 0

    Pure geometry, no KWin types, so it can be reasoned about (and tested)
    on its own. Windows are opaque handles.

    SPDX-FileCopyrightText: 2022-2026 vaxerski (Hyprland), see LICENSES/BSD-3-Clause-Hyprland.txt
    SPDX-License-Identifier: BSD-3-Clause
*/

#pragma once

#include <QPointF>
#include <QRectF>

#include <memory>
#include <vector>

namespace Dwindle
{

using Handle = const void *;

enum Corner : unsigned {
    CornerNone = 0,
    CornerTopLeft = 1 << 0,
    CornerTopRight = 1 << 1,
    CornerBottomRight = 1 << 2,
    CornerBottomLeft = 1 << 3,
};

inline bool edgeLeft(unsigned c) { return c & (CornerTopLeft | CornerBottomLeft); }
inline bool edgeRight(unsigned c) { return c & (CornerTopRight | CornerBottomRight); }
inline bool edgeTop(unsigned c) { return c & (CornerTopLeft | CornerTopRight); }
inline bool edgeBottom(unsigned c) { return c & (CornerBottomLeft | CornerBottomRight); }

struct Node
{
    Node *parent = nullptr;
    Node *children[2] = {nullptr, nullptr};
    bool isNode = false; // container (true) or leaf (false)
    bool splitTop = false; // true: top/bottom split, false: left/right split
    double splitRatio = 1.0; // 0.1 .. 1.9, 1.0 = even
    QRectF box;
    Handle window = nullptr;

    void recalcRecursive();
};

class Tree
{
public:
    void setWorkArea(const QRectF &area);
    QRectF workArea() const { return m_workArea; }

    bool isEmpty() const { return m_nodes.empty(); }
    bool contains(Handle w) const { return nodeFor(w) != nullptr; }
    Node *nodeFor(Handle w) const;
    Node *root() const;
    std::vector<Node *> leaves() const;

    // Closest leaf to a point (distance to the box, 0 when inside).
    Node *closest(const QPointF &p, Handle skip = nullptr) const;

    // Size the new window would get if inserted next to `openingOn`
    // (the whole work area when the tree is empty).
    QSizeF predictedSlot(Handle openingOn) const;

    // Hyprland addTarget(): split `openingOn` (or the leaf closest to the
    // cursor when it is null / not in this tree) and put `w` on the side the
    // cursor is on.
    void insert(Handle w, Handle openingOn, const QPointF &cursor);

    // Hyprland removeTarget(): sibling takes the parent's place.
    void remove(Handle w);

    // Hyprland resizeTarget() with smart_resizing = 1. `delta` is the cursor
    // movement since the last call, `corner` the grabbed corner.
    void resize(Handle w, const QPointF &delta, unsigned corner);

    void swap(Handle a, Handle b);

    void recalc();

private:
    Node *newNode();
    void erase(Node *n);

    QRectF m_workArea;
    std::vector<std::unique_ptr<Node>> m_nodes;
};

} // namespace Dwindle
