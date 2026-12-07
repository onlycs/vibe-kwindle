/*
    SPDX-FileCopyrightText: 2022-2026 vaxerski (Hyprland), see LICENSES/BSD-3-Clause-Hyprland.txt
    SPDX-License-Identifier: BSD-3-Clause
*/

#include "tree.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace Dwindle
{

static QRectF noNegativeSize(QRectF r)
{
    r.setWidth(std::max(0.0, r.width()));
    r.setHeight(std::max(0.0, r.height()));
    return r;
}

// Hyprland's STICKS(): edges within 2 px count as touching.
static bool sticks(double a, double b)
{
    return std::abs(a - b) < 2;
}

static double distanceSquared(const QPointF &p, const QRectF &r)
{
    const double dx = std::max({r.left() - p.x(), 0.0, p.x() - r.right()});
    const double dy = std::max({r.top() - p.y(), 0.0, p.y() - r.bottom()});
    return dx * dx + dy * dy;
}

void Node::recalcRecursive()
{
    if (children[0]) {
        // preserve_split = true: splitTop is fixed when the split is created.
        if (!splitTop) {
            const double first = box.width() / 2.0 * splitRatio;
            children[0]->box = noNegativeSize(QRectF(box.x(), box.y(), first, box.height()));
            children[1]->box = noNegativeSize(QRectF(box.x() + first, box.y(), box.width() - first, box.height()));
        } else {
            const double first = box.height() / 2.0 * splitRatio;
            children[0]->box = noNegativeSize(QRectF(box.x(), box.y(), box.width(), first));
            children[1]->box = noNegativeSize(QRectF(box.x(), box.y() + first, box.width(), box.height() - first));
        }
        children[0]->recalcRecursive();
        children[1]->recalcRecursive();
    }
}

void Tree::setWorkArea(const QRectF &area)
{
    m_workArea = area;
}

Node *Tree::newNode()
{
    m_nodes.push_back(std::make_unique<Node>());
    return m_nodes.back().get();
}

void Tree::erase(Node *n)
{
    std::erase_if(m_nodes, [n](const auto &p) {
        return p.get() == n;
    });
}

Node *Tree::nodeFor(Handle w) const
{
    if (!w) {
        return nullptr;
    }
    for (const auto &n : m_nodes) {
        if (!n->isNode && n->window == w) {
            return n.get();
        }
    }
    return nullptr;
}

Node *Tree::root() const
{
    for (const auto &n : m_nodes) {
        if (!n->parent) {
            return n.get();
        }
    }
    return nullptr;
}

std::vector<Node *> Tree::leaves() const
{
    std::vector<Node *> out;
    for (const auto &n : m_nodes) {
        if (!n->isNode) {
            out.push_back(n.get());
        }
    }
    return out;
}

Node *Tree::closest(const QPointF &p, Handle skip) const
{
    Node *res = nullptr;
    double best = std::numeric_limits<double>::max();
    for (const auto &n : m_nodes) {
        if (n->isNode || (skip && n->window == skip)) {
            continue;
        }
        const double d = distanceSquared(p, n->box);
        if (!res || d < best) {
            res = n.get();
            best = d;
        }
    }
    return res;
}

QSizeF Tree::predictedSlot(Handle openingOn) const
{
    // Hyprland compares the max size against the full box of the node being
    // split (not the half the window ends up in), so do the same.
    if (const Node *n = nodeFor(openingOn)) {
        return n->box.size();
    }
    return m_workArea.size();
}

void Tree::insert(Handle w, Handle openingOnWindow, const QPointF &cursor)
{
    if (nodeFor(w)) {
        return;
    }

    Node *node = newNode();
    node->window = w;
    node->isNode = false;

    Node *openingOn = nodeFor(openingOnWindow);
    if (!openingOn || openingOn->window == w) {
        openingOn = closest(cursor, w);
    }

    // First window: take the whole work area.
    if (!openingOn) {
        node->box = m_workArea;
        return;
    }

    Node *parent = newNode();
    parent->box = openingOn->box;
    parent->parent = openingOn->parent;
    parent->isNode = true;
    parent->splitRatio = 1.0; // default_split_ratio

    const bool sideBySide = parent->box.width() > parent->box.height(); // split_width_multiplier = 1
    parent->splitTop = !sideBySide;

    // force_split = 0: the new window goes on whichever half the cursor is in.
    const bool cursorInFirstHalf = sideBySide ? cursor.x() < parent->box.x() + parent->box.width() / 2.0
                                              : cursor.y() < parent->box.y() + parent->box.height() / 2.0;
    if (cursorInFirstHalf) {
        parent->children[0] = node;
        parent->children[1] = openingOn;
    } else {
        parent->children[0] = openingOn;
        parent->children[1] = node;
    }

    if (Node *grand = openingOn->parent) {
        if (grand->children[0] == openingOn) {
            grand->children[0] = parent;
        } else {
            grand->children[1] = parent;
        }
    }

    openingOn->parent = parent;
    node->parent = parent;

    parent->recalcRecursive();
    recalc();
}

void Tree::remove(Handle w)
{
    Node *node = nodeFor(w);
    if (!node) {
        return;
    }

    Node *parent = node->parent;
    if (!parent) {
        erase(node);
        return;
    }

    Node *sibling = parent->children[0] == node ? parent->children[1] : parent->children[0];
    sibling->parent = parent->parent;

    if (Node *grand = parent->parent) {
        if (grand->children[0] == parent) {
            grand->children[0] = sibling;
        } else {
            grand->children[1] = sibling;
        }
    }

    erase(parent);
    erase(node);

    recalc();
}

void Tree::resize(Handle w, const QPointF &delta, unsigned corner)
{
    Node *node = nodeFor(w);
    if (!node) {
        return;
    }

    const QRectF box = node->box;
    const QRectF area = m_workArea;
    const bool displayLeft = sticks(box.left(), area.left());
    const bool displayRight = sticks(box.x() + box.width(), area.x() + area.width());
    const bool displayTop = sticks(box.top(), area.top());
    const bool displayBottom = sticks(box.y() + box.height(), area.y() + area.height());

    QPointF allowed = delta;
    if (displayLeft && displayRight) {
        allowed.setX(0);
    }
    if (displayTop && displayBottom) {
        allowed.setY(0);
    }

    // An edge that sits on the monitor border can't move, so grabbing near it
    // drives the opposite (inner) edge instead.
    const bool left = edgeLeft(corner) || displayRight;
    const bool top = edgeTop(corner) || displayBottom;
    const bool right = edgeRight(corner) || displayLeft;
    const bool bottom = edgeBottom(corner) || displayTop;
    const bool none = corner == CornerNone;

    Node *vOuter = nullptr;
    Node *vInner = nullptr;
    Node *hOuter = nullptr;
    Node *hInner = nullptr;

    for (Node *cur = node; cur && cur->parent; cur = cur->parent) {
        Node *p = cur->parent;

        if (!vOuter && p->splitTop && (none || (top && p->children[1] == cur) || (bottom && p->children[0] == cur))) {
            vOuter = cur;
        } else if (!vOuter && !vInner && p->splitTop) {
            vInner = cur;
        } else if (!hOuter && !p->splitTop && (none || (left && p->children[1] == cur) || (right && p->children[0] == cur))) {
            hOuter = cur;
        } else if (!hOuter && !hInner && !p->splitTop) {
            hInner = cur;
        }

        if (vOuter && hOuter) {
            break;
        }
    }

    if (hOuter) {
        hOuter->parent->splitRatio = std::clamp(hOuter->parent->splitRatio + allowed.x() * 2.0 / hOuter->parent->box.width(), 0.1, 1.9);

        if (hInner) {
            const double original = hInner->box.width();
            hOuter->parent->recalcRecursive();
            if (hInner->parent->children[0] == hInner) {
                hInner->parent->splitRatio = std::clamp((original - allowed.x()) / hInner->parent->box.width() * 2.0, 0.1, 1.9);
            } else {
                hInner->parent->splitRatio = std::clamp(2 - (original + allowed.x()) / hInner->parent->box.width() * 2.0, 0.1, 1.9);
            }
            hInner->parent->recalcRecursive();
        } else {
            hOuter->parent->recalcRecursive();
        }
    }

    if (vOuter) {
        vOuter->parent->splitRatio = std::clamp(vOuter->parent->splitRatio + allowed.y() * 2.0 / vOuter->parent->box.height(), 0.1, 1.9);

        if (vInner) {
            const double original = vInner->box.height();
            vOuter->parent->recalcRecursive();
            if (vInner->parent->children[0] == vInner) {
                vInner->parent->splitRatio = std::clamp((original - allowed.y()) / vInner->parent->box.height() * 2.0, 0.1, 1.9);
            } else {
                vInner->parent->splitRatio = std::clamp(2 - (original + allowed.y()) / vInner->parent->box.height() * 2.0, 0.1, 1.9);
            }
            vInner->parent->recalcRecursive();
        } else {
            vOuter->parent->recalcRecursive();
        }
    }
}

void Tree::swap(Handle a, Handle b)
{
    Node *na = nodeFor(a);
    Node *nb = nodeFor(b);
    if (na) {
        na->window = b;
    }
    if (nb) {
        nb->window = a;
    }
}

void Tree::recalc()
{
    if (Node *r = root()) {
        r->box = m_workArea;
        r->recalcRecursive();
    }
}

} // namespace Dwindle
