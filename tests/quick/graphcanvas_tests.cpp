#include "shelfkit/quick/graphcanvas.h"
#include "shelfkit/quick/graphdrawing.h"
#include "suite.h"

#include <QGuiApplication>
#include <QImage>
#include <QPainter>
#include <QSignalSpy>
#include <QTest>
#include <algorithm>

// The drawing and the canvas, as Omabook had their tests, and the keyboard's
// walk over them.
using shelfkit::GraphCanvas;
using shelfkit::GraphDrawing;

namespace {

// A graph that is nobody's: only what a drawing is asked for. What the
// canvas and the layout can do with this, they can do for any owner.
class Sketch : public GraphDrawing {
public:
    void show(const QList<Node> &nodes, const QList<Edge> &edges) {
        m_nodes = nodes;
        m_edges = edges;
        m_beside = QList<QList<int>>(nodes.size());
        for (const Edge &edge : edges) {
            m_beside[edge.from] << edge.to;
            m_beside[edge.to] << edge.from;
        }
        layOut(1);
        emit changed();
        emit moved();
    }
    void centreOn(qint64 node) { m_around = node; }
    void select(qint64 node) {
        m_selected = node;
        emit selectedChanged();
    }

    const QList<Node> &nodes() const override { return m_nodes; }
    const QList<Edge> &edges() const override { return m_edges; }
    int rowOf(qint64 node) const override {
        const auto found = std::ranges::find(m_nodes, node, &Node::id);
        return found == m_nodes.end() ? -1 : static_cast<int>(found - m_nodes.begin());
    }
    const QList<int> &beside(int row) const override { return m_beside.at(row); }
    qint64 selected() const override { return m_selected; }
    qint64 around() const override { return m_around; }
    const QPainterPath &glyph(const QString &) const override { return m_glyph; }

private:
    QList<Node> m_nodes;
    QList<Edge> m_edges;
    QList<QList<int>> m_beside;
    qint64 m_selected = 0, m_around = 0;
    QPainterPath m_glyph;
};

GraphDrawing::Node nodeAt(qint64 id, const QString &name, double x, bool fixed) {
    GraphDrawing::Node node;
    node.id = id;
    node.kind = "track";
    node.name = name;
    node.color = "blue";
    node.degree = 1;
    node.at = QPointF(x, 0);
    node.fixed = fixed;
    return node;
}

// Three nodes in a row, a hundred apart, the last an outer one in a color
// the palette hasn't got.
QList<GraphDrawing::Node> threeInARow(bool fixed) {
    QList<GraphDrawing::Node> nodes{nodeAt(1, "One", -100, fixed), nodeAt(2, "Two", 0, fixed), nodeAt(3, "Three", 100, fixed)};
    nodes[1].degree = 2;
    nodes[2].kind = "label";
    nodes[2].color = "green";
    nodes[2].caption = "Elsewhere";
    nodes[2].outer = true;
    return nodes;
}

const QList<GraphDrawing::Edge> chain{{.from = 0, .to = 1, .kind = "follows", .across = false},
                                      {.from = 1, .to = 2, .kind = "is on", .across = true}};

} // namespace

class GraphCanvasTests : public QObject {
    Q_OBJECT

private slots:
    // A test that opened a window on the developer's desktop would not run in CI.
    void runsOffscreen() { QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen")); }

    void nodesTheOwnerPlacedAndFixedStayThere() {
        // An owner that places every node itself gets no simulation at all:
        // the places are kept, and nothing settles or moves afterwards.
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        const QList<QPointF> given{{-100, 0}, {0, 0}, {100, 0}};
        QCOMPARE(sketch.positions(), given);
        QVERIFY(!sketch.settling());
        QSignalSpy moved(&sketch, &GraphDrawing::moved);
        QTest::qWait(60);
        QCOMPARE(moved.count(), 0);
        sketch.settleNow();
        QCOMPARE(sketch.positions(), given);
    }

    void aFixedNodeStaysWhileTheOthersSettle() {
        QList<GraphDrawing::Node> nodes = threeInARow(false);
        nodes[0].fixed = true;
        nodes[1].at.reset();
        nodes[2].at.reset();
        nodes[2].outer = false;
        Sketch sketch;
        sketch.show(nodes, chain);
        sketch.settleNow();
        QVERIFY(!sketch.settling());
        QCOMPARE(sketch.positions().at(0), QPointF(-100, 0));
        // The others were given places of their own, apart from each other.
        QVERIFY(QLineF(sketch.positions().at(1), sketch.positions().at(2)).length() > 12);
        QVERIFY(QLineF(sketch.positions().at(0), sketch.positions().at(1)).length() > 12);
    }

    void theCanvasPointsPansAndZoomsOverAnyDrawing() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        canvas.setSize(QSizeF(600, 400));
        canvas.setDrawing(&sketch);
        canvas.fit(false);

        // Each node is found where it is drawn, and nothing where none is.
        for (const qint64 node : {1, 2, 3}) {
            const QPointF at = canvas.pointOf(node);
            QVERIFY(QRectF(0, 0, 600, 400).contains(at));
            QCOMPARE(canvas.nodeAt(at.x(), at.y()), node);
        }
        QCOMPARE(canvas.nodeAt(canvas.pointOf(2).x(), 20), 0);
        QCOMPARE(canvas.pointOf(9), QPointF(-1, -1));

        // The places the owner gave are kept to scale: the middle one in the middle.
        QCOMPARE(canvas.pointOf(2).x() - canvas.pointOf(1).x(), canvas.pointOf(3).x() - canvas.pointOf(2).x());
        const QPointF before = canvas.pointOf(2);
        canvas.panBy(30, -10);
        QCOMPARE(canvas.pointOf(2), before + QPointF(30, -10));
        const double zoom = canvas.zoom();
        // About a point, which zooms at once and leaves that point where it is.
        canvas.zoomBy(2, canvas.pointOf(2).x(), canvas.pointOf(2).y());
        QCOMPARE(canvas.zoom(), zoom * 2);
        QCOMPARE(canvas.pointOf(2), before + QPointF(30, -10));
        QCOMPARE(sketch.positions().at(1), QPointF(0, 0));
    }

    void aNodeIsDrawnInTheColorItsOwnerNamed() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        canvas.setSize(QSizeF(600, 400));
        canvas.setColors({{"blue", QColor("#0000ff")}});
        canvas.setForeground(Qt::white);
        canvas.setBackground(Qt::black);
        canvas.setDrawing(&sketch);
        canvas.fit(false);
        QImage frame(600, 400, QImage::Format_ARGB32_Premultiplied);
        frame.fill(Qt::black);
        {
            QPainter painter(&frame);
            canvas.paint(&painter);
        }
        QCOMPARE(frame.pixelColor(canvas.pointOf(1).toPoint()), QColor("#0000ff"));
        // A name the palette hasn't got is muted: between the two inks, and gray.
        const QColor outer = frame.pixelColor(canvas.pointOf(3).toPoint());
        QCOMPARE(outer.red(), outer.blue());
        QVERIFY(outer.red() > 0 && outer.red() < 255);
    }

    // --- The keyboard ---

    void theKeyboardWalksTheEdgesFirst() {
        // One in the middle, an edge to the far right, and a nearer node to
        // the right that no edge leads to.
        QList<GraphDrawing::Node> nodes{nodeAt(1, "Middle", 0, true), nodeAt(2, "Far", 200, true), nodeAt(3, "Near", 60, true),
                                        nodeAt(4, "Left", -80, true)};
        nodes[2].at = QPointF(60, 20);
        Sketch sketch;
        sketch.show(nodes, {{.from = 0, .to = 1, .kind = "follows", .across = false}});
        // Along the edge, though another node is nearer that way.
        QCOMPARE(sketch.toward(1, "right"), 2);
        // No edge leads left: the nearest node that way, so none is out of reach.
        QCOMPARE(sketch.toward(1, "left"), 4);
        // Nothing more than sixty degrees off counts: the near one is a
        // little below, but far more to the side, so nothing is below.
        QCOMPARE(sketch.toward(1, "up"), 0);
        QCOMPARE(sketch.toward(1, "down"), 0);
        // From it, up and to the left, the middle is within reach.
        QCOMPARE(sketch.toward(3, "left"), 1);
        QCOMPARE(sketch.toward(2, "right"), 0);
        // It only says where to go; what is selected is the owner's.
        QCOMPARE(sketch.selected(), 0);
    }

    void theKeyboardStartsFromTheCentreOrTheBestConnected() {
        Sketch sketch;
        QCOMPARE(sketch.toward(0, "left"), 0);
        sketch.show(threeInARow(true), chain);
        // Nothing to walk from: the best connected node, the middle one.
        QCOMPARE(sketch.toward(0, "left"), 2);
        QCOMPARE(sketch.toward(42, "right"), 2);
        sketch.centreOn(3);
        QCOMPARE(sketch.toward(0, "up"), 3);
    }

    void theCanvasFindsWhereTheKeyboardWent() {
        // What the keyboard reaches, the canvas shows where it is: an owner
        // walks by toward(), selects, and the canvas reveals and rings it.
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        canvas.setSize(QSizeF(600, 400));
        canvas.setDrawing(&sketch);
        canvas.fit(false);
        qint64 at = sketch.toward(0, "left");
        for (const QString way : {"left", "right", "right"}) {
            at = sketch.toward(at, way);
            sketch.select(at);
            canvas.reveal(at);
            const QPointF point = canvas.pointOf(at);
            QCOMPARE(canvas.nodeAt(point.x(), point.y()), at);
        }
        QCOMPARE(at, 3);
    }
};

SHELFKIT_TEST(GraphCanvasTests)
#include "graphcanvas_tests.moc"
