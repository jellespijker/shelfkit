#include "shelfkit/core/graphlayout.h"
#include "suite.h"

#include <QCoreApplication>
#include <QElapsedTimer>
#include <QLineF>
#include <QTest>
#include <cmath>

// The layout's tests, as Omabook had them for its graph view.
using shelfkit::GraphLayout;

namespace {

// A graph of a given size with the shape real ones have: a few hubs that
// much hangs off, chains, and loose ends. The same every time.
QList<QPair<int, int>> madeUpEdges(int count) {
    QList<QPair<int, int>> edges;
    quint32 state = 12345;
    const auto next = [&] {
        state = state * 1664525u + 1013904223u;
        return state >> 8;
    };
    for (int node = 1; node < count; ++node) {
        // Most hang off an earlier node, the early ones more often.
        const int other = int(next() % quint32(node)) / (next() % 3 == 0 ? 1 : 4);
        edges.append({node, other});
        if (next() % 5 == 0)
            edges.append({node, int(next() % quint32(count))});
    }
    return edges;
}

double nearestPair(const QList<QPointF> &at) {
    double nearest = 1e9;
    for (int a = 0; a < at.size(); ++a)
        for (int b = a + 1; b < at.size(); ++b)
            nearest = std::min(nearest, std::hypot(at.at(a).x() - at.at(b).x(), at.at(a).y() - at.at(b).y()));
    return nearest;
}

} // namespace

class GraphLayoutTests : public QObject {
    Q_OBJECT

private slots:
    // What shelfkit_core holds runs with no window: no QGuiApplication exists here.
    void runsWithNoWindow() {
        QVERIFY(QCoreApplication::instance() != nullptr);
        QVERIFY(!QCoreApplication::instance()->inherits("QGuiApplication"));
    }

    void theSameGraphIsTheSamePicture() {
        const QList<QPair<int, int>> edges = madeUpEdges(120);
        GraphLayout one, other;
        one.start(120, edges);
        other.start(120, edges);
        one.settle();
        // Stepped a little at a time, as the window does, it ends the same.
        while (other.step()) {
        }
        QVERIFY(one.settled() && other.settled());
        QCOMPARE(one.positions(), other.positions());
        QVERIFY(one.steps() > 10);
        // And it stops: a settled layout no longer moves.
        const QList<QPointF> settled = one.positions();
        QVERIFY(!one.step());
        QCOMPARE(one.positions(), settled);
    }

    void everyNodeFixedIsThePictureAsGiven() {
        // A caller that places and fixes every node gets its places back,
        // with no step of the simulation: positions out are positions in.
        const QList<QPointF> given{{-100, 3}, {0, 0}, {100, -7}, {0, 0}, {35.5, 80}};
        QList<bool> ring(5, false);
        ring[4] = true;
        GraphLayout layout;
        layout.start(5, madeUpEdges(5), given, QList<bool>(5, true), 1, ring, QList<bool>(5, true));
        QVERIFY(layout.settled());
        QCOMPARE(layout.positions(), given);
        QVERIFY(!layout.step());
        layout.settle();
        QCOMPARE(layout.steps(), 0);
        QCOMPARE(layout.positions(), given);
    }

    void nothingPilesUp() {
        for (const int count : {1, 2, 40, 400}) {
            GraphLayout layout;
            layout.start(count, madeUpEdges(count));
            // Before a single step no two nodes share a spot.
            if (count > 1)
                QVERIFY2(nearestPair(layout.positions()) > 1, qPrintable(QString::number(count)));
            layout.settle();
            if (count > 1) {
                QVERIFY2(nearestPair(layout.positions()) > 12,
                         qPrintable(QString("%1: %2").arg(count).arg(nearestPair(layout.positions()))));
                // Nor is it flung apart: the picture is about as wide as its nodes need.
                const QRectF box = layout.bounds();
                QVERIFY2(std::max(box.width(), box.height()) < GraphLayout::spacing * (4 + 3 * std::sqrt(double(count))),
                         qPrintable(QString("%1: %2 x %3").arg(count).arg(box.width()).arg(box.height())));
                // It stays around the middle.
                QVERIFY(std::abs(box.center().x()) < box.width() / 3 + 1 && std::abs(box.center().y()) < box.height() / 3 + 1);
            }
        }
        // Nodes with no edges at all still spread out.
        GraphLayout loose;
        loose.start(50, {});
        loose.settle();
        QVERIFY(nearestPair(loose.positions()) > 12);
    }

    void twoThousandNodesSettleInTime() {
        // How fast this machine and this build are, by a layout a tenth the
        // size: a sanitizer build is several times slower than a release
        // one, and what is asked is that two thousand nodes cost what they
        // should next to two hundred, not a number of seconds.
        QElapsedTimer clock;
        clock.start();
        GraphLayout small;
        small.start(200, madeUpEdges(200));
        small.settle();
        const double reference = std::max(1.0, clock.nsecsElapsed() / 1e6);
        const int count = 2000;
        GraphLayout layout, whole;
        whole.start(count, madeUpEdges(count));
        clock.restart();
        QVERIFY(whole.step());
        // One step is the least a slice can be.
        const double oneStep = clock.nsecsElapsed() / 1e6;
        whole.settle();
        clock.restart();
        layout.start(count, madeUpEdges(count));
        // No slice of it holds the window up for long.
        qint64 longest = 0;
        while (true) {
            QElapsedTimer slice;
            slice.start();
            const bool more = layout.run(6);
            longest = std::max(longest, slice.elapsed());
            if (!more)
                break;
        }
        const qint64 took = clock.elapsed();
        qInfo() << "2000 nodes settled in" << took << "ms over" << layout.steps() << "steps; longest slice" << longest << "ms; one step"
                << oneStep << "ms; 200 nodes in" << reference << "ms";
        QVERIFY(layout.settled());
        // Ten times the nodes cost a little more than ten times the work a
        // step (the pushing apart is n log n), over about as many steps.
        QVERIFY2(took < reference * 60 + 200, qPrintable(QString("%1 ms against %2 ms for 200 nodes").arg(took).arg(reference)));
        // A slice ends with the step that is running when its time is up.
        QVERIFY2(longest < 6 + oneStep * 4 + 20, qPrintable(QString("%1 ms, a step being %2 ms").arg(longest).arg(oneStep)));
        QVERIFY(layout.steps() <= 400);
        // The slices only decide when the steps happen: however the time
        // fell, it took the same steps to the same picture as in one go.
        QCOMPARE(layout.steps(), whole.steps());
        QCOMPARE(layout.positions(), whole.positions());
        QVERIFY2(nearestPair(layout.positions()) > 6, qPrintable(QString::number(nearestPair(layout.positions()))));
    }

    void aGraphThatGrowsKeepsItsShape() {
        QList<QPair<int, int>> edges = madeUpEdges(60);
        GraphLayout layout;
        layout.start(60, edges);
        layout.settle();
        const QList<QPointF> before = layout.positions();
        const double size = std::max(layout.bounds().width(), layout.bounds().height());
        // Two more nodes join, each on a node that was there.
        edges.append({60, 3});
        edges.append({61, 40});
        QList<QPointF> known = before;
        known << QPointF() << QPointF();
        QList<bool> placed(60, true);
        placed << false << false;
        layout.start(62, edges, known, placed);
        // They start beside what they hang off.
        QVERIFY(QLineF(layout.positions().at(60), before.at(3)).length() < GraphLayout::spacing);
        layout.settle();
        double moved = 0;
        for (int node = 0; node < 60; ++node)
            moved = std::max(moved, QLineF(layout.positions().at(node), before.at(node)).length());
        QVERIFY2(moved < size / 3, qPrintable(QString("%1 of %2").arg(moved).arg(size)));
    }

    void theRingStaysOutsideAndLeavesTheInsideAlone() {
        // Forty nodes, and five more around them, each tied to one inside.
        QList<QPair<int, int>> edges = madeUpEdges(40);
        GraphLayout alone;
        alone.start(40, edges);
        alone.settle();
        QList<bool> ring(40, false);
        for (int outer = 0; outer < 5; ++outer) {
            ring << true;
            edges.append({40 + outer, outer * 7});
        }
        edges.append({40, 12});
        GraphLayout ringed, again;
        ringed.start(45, edges, {}, {}, 1, ring);
        again.start(45, edges, {}, {}, 1, ring);
        ringed.settle();
        again.settle();
        QVERIFY(ringed.settled());
        QCOMPARE(ringed.positions(), again.positions());
        // The inside is the very picture it is without the ring.
        QCOMPARE(ringed.positions().mid(0, 40), alone.positions());
        // Every node of the ring is outside the box around the others, and none on another.
        QRectF inside(alone.positions().first(), QSizeF(0, 0));
        for (const QPointF &at : alone.positions())
            inside |= QRectF(at, QSizeF(0, 0)).adjusted(-1, -1, 1, 1);
        for (int outer = 40; outer < 45; ++outer)
            QVERIFY2(!inside.contains(ringed.positions().at(outer)), qPrintable(QString::number(outer)));
        QVERIFY(nearestPair(ringed.positions()) > 12);
        // Nor is it flung far off: an edge's length or three from the inside.
        const QRectF all = ringed.bounds();
        QVERIFY2(all.width() < inside.width() + GraphLayout::spacing * 8 && all.height() < inside.height() + GraphLayout::spacing * 8,
                 qPrintable(QString("%1 x %2 around %3 x %4").arg(all.width()).arg(all.height()).arg(inside.width()).arg(inside.height())));
        // Added to a picture that has settled, with the inside held, nothing inside moves at all.
        QList<QPointF> known = alone.positions();
        QList<bool> placed(40, true), fixed(40, true);
        for (int outer = 0; outer < 5; ++outer) {
            known << QPointF();
            placed << false;
            fixed << false;
        }
        GraphLayout added;
        added.start(45, edges, known, placed, 1, ring, fixed);
        QVERIFY(!added.settled());
        added.settle();
        QCOMPARE(added.positions().mid(0, 40), alone.positions());
        for (int outer = 40; outer < 45; ++outer)
            QVERIFY(!inside.contains(added.positions().at(outer)));
    }
};

SHELFKIT_TEST(GraphLayoutTests)
#include "graphlayout_tests.moc"
