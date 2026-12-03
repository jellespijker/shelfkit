#include "shelfkit/quick/graphdrawing.h"

#include <QPair>
#include <algorithm>
#include <cmath>

namespace {

using namespace std::chrono_literals;

// A frame's worth between two steps of settling, and how long a step may take of it.
constexpr auto frame = 16ms;
constexpr int stepMilliseconds = 6;
// Up to this many nodes are laid out well before they are first seen.
constexpr int small = 300;
constexpr int firstMilliseconds = 24, firstMillisecondsLarge = 4;

} // namespace

namespace shelfkit {

GraphDrawing::GraphDrawing(QObject *parent) : QObject(parent) {
    // The picture settles a few milliseconds at a time between frames.
    m_settle.setInterval(frame);
    connect(&m_settle, &QTimer::timeout, this, [this] {
        const bool more = m_layout.run(stepMilliseconds);
        emit moved();
        if (!more) {
            m_settle.stop();
            emit settlingChanged();
        }
    });
}

void GraphDrawing::layOut(double aspect) {
    const QList<Node> &all = nodes();
    const int count = static_cast<int>(all.size());
    QList<QPointF> known(count);
    QList<bool> placed(count, false);
    QList<bool> ring(count, false);
    QList<bool> fixed(count, false);
    for (int row = 0; row < count; ++row) {
        const Node &node = all.at(row);
        known[row] = node.at.value_or(QPointF());
        placed[row] = node.at.has_value();
        ring[row] = node.outer;
        fixed[row] = node.fixed;
    }
    QList<QPair<int, int>> pairs;
    pairs.reserve(edges().size());
    for (const Edge &edge : edges())
        pairs.append({edge.from, edge.to});

    const bool wasSettling = settling();
    m_layout.start(count, pairs, known, placed, aspect, ring, fixed);
    if (m_layout.run(count <= small ? firstMilliseconds : firstMillisecondsLarge))
        m_settle.start();
    else
        m_settle.stop();
    if (wasSettling != settling())
        emit settlingChanged();
}

void GraphDrawing::settleNow() {
    m_layout.settle();
    if (m_settle.isActive()) {
        m_settle.stop();
        emit settlingChanged();
    }
    emit moved();
}

const QList<GraphDrawing::Guide> &GraphDrawing::guides() const {
    static const QList<Guide> none;
    return none;
}

const QList<GraphDrawing::RimLabel> &GraphDrawing::rimLabels() const {
    static const QList<RimLabel> none;
    return none;
}

qint64 GraphDrawing::toward(qint64 from, const QString &direction) const {
    const QList<Node> &all = nodes();
    if (all.isEmpty())
        return 0;
    const int here = rowOf(from);
    if (here < 0) {
        // Nowhere yet: the centre, or the best connected node (the first of
        // them, when several are).
        const int centre = rowOf(around());
        return centre >= 0 ? all.at(centre).id : std::ranges::max_element(all, {}, &Node::degree)->id;
    }
    const QPointF way = direction == "left"    ? QPointF(-1, 0)
                        : direction == "right" ? QPointF(1, 0)
                        : direction == "up"    ? QPointF(0, -1)
                                               : QPointF(0, 1);
    const QList<QPointF> &at = positions();
    if (at.size() != all.size())
        return 0;
    // How far a node is that way, counting what is off to the side double;
    // nothing for a node more than sixty degrees off.
    const auto cost = [&](int row) {
        const QPointF to = at.at(row) - at.at(here);
        const double along = to.x() * way.x() + to.y() * way.y();
        const double across = std::abs(to.x() * way.y() - to.y() * way.x());
        return along <= 0 || across > along * 1.75 ? -1.0 : along + across * 2;
    };
    int best = -1;
    double least = 0;
    const auto consider = [&](int row) {
        const double costs = row == here ? -1 : cost(row);
        if (costs >= 0 && (best < 0 || costs < least)) {
            best = row;
            least = costs;
        }
    };
    for (const int row : beside(here))
        consider(row);
    for (int row = 0; best < 0 && row < all.size(); ++row)
        consider(row);
    return best >= 0 ? all.at(best).id : 0;
}

} // namespace shelfkit
