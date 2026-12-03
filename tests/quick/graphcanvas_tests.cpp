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
    const QList<Guide> &guides() const override { return m_guides; }
    const QList<RimLabel> &rimLabels() const override { return m_rim; }
    void put(const QList<Guide> &guides, const QList<RimLabel> &rim) {
        m_guides = guides;
        m_rim = rim;
        emit changed();
    }

private:
    QList<Node> m_nodes;
    QList<Edge> m_edges;
    QList<QList<int>> m_beside;
    qint64 m_selected = 0, m_around = 0;
    QPainterPath m_glyph;
    QList<Guide> m_guides;
    QList<RimLabel> m_rim;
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

// An edge as the owner would make one, everything else as the canvas draws it by default.
GraphDrawing::Edge edgeOf(int from, int to, const QString &kind, bool across = false) {
    GraphDrawing::Edge edge;
    edge.from = from;
    edge.to = to;
    edge.kind = kind;
    edge.across = across;
    return edge;
}

const QList<GraphDrawing::Edge> chain{edgeOf(0, 1, "follows"), edgeOf(1, 2, "is on", true)};

// A canvas of 600 by 400 over a drawing, in a theme of pure colors on black.
void look(GraphCanvas &canvas, GraphDrawing &drawing) {
    canvas.setSize(QSizeF(600, 400));
    canvas.setColors({{"blue", QColor("#0000ff")}, {"red", QColor("#ff0000")}, {"green", QColor("#00ff00")}});
    canvas.setForeground(Qt::white);
    canvas.setBackground(Qt::black);
    canvas.setAccent(Qt::yellow);
    canvas.setDrawing(&drawing);
    canvas.fit(false);
}

QImage frameOf(GraphCanvas &canvas) {
    QImage frame(600, 400, QImage::Format_ARGB32_Premultiplied);
    frame.fill(Qt::black);
    QPainter painter(&frame);
    canvas.paint(&painter);
    return frame;
}

// Two nodes far apart on one line, and the edges given between them.
void twoAndEdges(GraphDrawing *sketch, const QList<GraphDrawing::Edge> &edges) {
    QList<GraphDrawing::Node> nodes{nodeAt(1, "One", -100, true), nodeAt(2, "Two", 100, true)};
    static_cast<class Sketch *>(sketch)->show(nodes, edges);
}

// Where the edges between the two are sampled: between the left one's disc
// and the middle, where the canvas writes what an edge is. The edges these
// tests sample have no kind, so that nothing is written there at all: how
// wide a word is depends on the fonts, which CI's are not a desktop's (#5).
constexpr int across = 220;

// Down the view at `across`, over the edges between the two: the runs
// of pixels the edges lit, as [first, last] rows.
QList<QPair<int, int>> runsAcross(const QImage &frame, int x) {
    QList<QPair<int, int>> runs;
    for (int y = 0; y < frame.height(); ++y) {
        if (qMax(qMax(frame.pixelColor(x, y).red(), frame.pixelColor(x, y).green()), frame.pixelColor(x, y).blue()) <= 30)
            continue;
        if (!runs.isEmpty() && runs.last().second == y - 1)
            runs.last().second = y;
        else
            runs.append({y, y});
    }
    return runs;
}

// Along an edge's row between the two discs: the longest run of lit pixels
// and how many there are, which tell solid, dashed, dash-dotted and dotted apart.
QPair<int, int> alongEdge(const QImage &frame, int y, int from, int to) {
    int longest = 0, run = 0, lit = 0;
    for (int x = from; x <= to; ++x) {
        const bool on = frame.pixelColor(x, y).red() > 40;
        run = on ? run + 1 : 0;
        lit += on ? 1 : 0;
        longest = std::max(longest, run);
    }
    return {longest, lit};
}

// The row the edge between the two lies on: the brightest at `across`.
int edgeRow(const QImage &frame) {
    int best = 0;
    for (int y = 1; y < frame.height(); ++y)
        if (frame.pixelColor(across, y).red() > frame.pixelColor(across, best).red())
            best = y;
    return best;
}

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

    // --- What an owner may ask of a node ---

    void anOutlinedNodeIsARingAroundTheBackground() {
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[0].outlined = true;
        Sketch sketch;
        sketch.show(nodes, chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        const QImage frame = frameOf(canvas);
        const QPoint middle = canvas.pointOf(1).toPoint();
        QCOMPARE(frame.pixelColor(middle), QColor(Qt::black));
        // Out from the middle, the first ink is the ring, in the node's color, well out.
        int out = 1;
        while (out < 40 && frame.pixelColor(middle + QPoint(0, -out)) == QColor(Qt::black))
            ++out;
        QVERIFY2(out > 8 && out < 40, qPrintable(QString::number(out)));
        const QColor ring = frame.pixelColor(middle + QPoint(0, -out - 1));
        QVERIFY(ring.blue() > 100 && ring.red() == 0 && ring.green() == 0);
        // A disc, as before, is its color right through.
        QCOMPARE(frame.pixelColor(canvas.pointOf(2).toPoint()), QColor("#0000ff"));
    }

    void aFaintNodeStepsBackWhateverIsSelected() {
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[0].faint = true;
        Sketch sketch;
        sketch.show(nodes, chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        for (const qint64 selected : {0, 1}) {
            sketch.select(selected);
            const QImage frame = frameOf(canvas);
            const QColor faint = frame.pixelColor(canvas.pointOf(1).toPoint());
            QVERIFY2(faint.blue() > 0 && faint.blue() < 128, qPrintable(QString::number(faint.blue())));
        }
        // Nothing selected, the others are drawn full.
        sketch.select(0);
        QCOMPARE(frameOf(canvas).pixelColor(canvas.pointOf(2).toPoint()), QColor("#0000ff"));
    }

    void aScaledNodeIsDrawnAndFoundLarger() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        const QPointF one = canvas.pointOf(1);
        // Twenty pixels off the middle is beside the node as it is …
        QCOMPARE(canvas.nodeAt(one.x() + 20, one.y(), 0), 0);
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[0].scale = 2;
        sketch.show(nodes, chain);
        // … and on it, twice as large, where it is drawn too.
        QCOMPARE(canvas.nodeAt(one.x() + 20, one.y(), 0), 1);
        QCOMPARE(frameOf(canvas).pixelColor((one + QPointF(20, 0)).toPoint()), QColor("#0000ff"));
    }

    // --- What an owner may ask of an edge ---

    void anEdgeTakesItsOwnColorAndWidth() {
        Sketch sketch;
        GraphDrawing::Edge edge = edgeOf(0, 1, {});
        twoAndEdges(&sketch, {edge});
        GraphCanvas canvas;
        look(canvas, sketch);
        // As before: thin, in the ink, quiet.
        QImage frame = frameOf(canvas);
        QList<QPair<int, int>> runs = runsAcross(frame, across);
        QCOMPARE(runs.size(), 1);
        QVERIFY(runs.first().second - runs.first().first <= 2);
        const QColor ink = frame.pixelColor(across, edgeRow(frame));
        QVERIFY(ink.red() == ink.green() && ink.green() == ink.blue());

        edge.color = "red";
        edge.width = 6;
        twoAndEdges(&sketch, {edge});
        frame = frameOf(canvas);
        runs = runsAcross(frame, across);
        QCOMPARE(runs.size(), 1);
        QVERIFY2(runs.first().second - runs.first().first >= 4, qPrintable(QString::number(runs.first().second - runs.first().first)));
        const QColor red = frame.pixelColor(across, edgeRow(frame));
        QVERIFY(red.red() > 0 && red.green() == 0 && red.blue() == 0);
    }

    void anEdgeIsDrawnInItsOwnLine() {
        Sketch sketch;
        GraphCanvas canvas;
        twoAndEdges(&sketch, {edgeOf(0, 1, {})});
        look(canvas, sketch);
        const int from = int(canvas.pointOf(1).x()) + 30, to = across + 50;
        QMap<GraphDrawing::Line, QPair<int, int>> seen;
        int row = -1;
        for (const GraphDrawing::Line line :
             {GraphDrawing::Line::Solid, GraphDrawing::Line::Dashed, GraphDrawing::Line::DashDotted, GraphDrawing::Line::Dotted}) {
            GraphDrawing::Edge edge = edgeOf(0, 1, {});
            edge.color = "red";
            edge.width = 2;
            edge.line = line;
            twoAndEdges(&sketch, {edge});
            const QImage frame = frameOf(canvas);
            // The row is the solid line's: a dotted one may have a gap where it is looked for.
            if (row < 0)
                row = edgeRow(frame);
            seen[line] = alongEdge(frame, row, from, to);
        }
        const auto longest = [&](GraphDrawing::Line line) { return seen.value(line).first; };
        // Solid right through; then the dash and dot's long dash, the dash, the dot.
        QCOMPARE(longest(GraphDrawing::Line::Solid), to - from + 1);
        QVERIFY(longest(GraphDrawing::Line::DashDotted) > longest(GraphDrawing::Line::Dashed));
        QVERIFY(longest(GraphDrawing::Line::Dashed) > longest(GraphDrawing::Line::Dotted));
        QVERIFY(longest(GraphDrawing::Line::Dotted) > 0);
        QVERIFY(seen.value(GraphDrawing::Line::Dotted).second < seen.value(GraphDrawing::Line::Dashed).second);
    }

    void anEdgeAcrossIsStillDashedUnlessItsOwnerSaysOtherwise() {
        Sketch sketch;
        GraphCanvas canvas;
        GraphDrawing::Edge edge = edgeOf(0, 1, {}, true);
        twoAndEdges(&sketch, {edge});
        look(canvas, sketch);
        const int from = int(canvas.pointOf(1).x()) + 30, to = across + 50;
        QImage frame = frameOf(canvas);
        // In the accent (yellow: red and green), with gaps.
        QVERIFY(alongEdge(frame, edgeRow(frame), from, to).first < to - from + 1);
        edge.line = GraphDrawing::Line::Solid;
        twoAndEdges(&sketch, {edge});
        frame = frameOf(canvas);
        QCOMPARE(alongEdge(frame, edgeRow(frame), from, to).first, to - from + 1);
    }

    void aFaintEdgeIsPalerAndNeverLit() {
        Sketch sketch;
        GraphCanvas canvas;
        GraphDrawing::Edge edge = edgeOf(0, 1, {});
        edge.color = "red";
        twoAndEdges(&sketch, {edge});
        look(canvas, sketch);
        QImage frame = frameOf(canvas);
        const int plain = frame.pixelColor(across, edgeRow(frame)).red();
        edge.faint = true;
        twoAndEdges(&sketch, {edge});
        frame = frameOf(canvas);
        const int faint = frame.pixelColor(across, edgeRow(frame)).red();
        QVERIFY2(faint > 0 && faint < plain, qPrintable(QString("%1 against %2").arg(faint).arg(plain)));
        // An edge of the selected node is lit, unless it is faint.
        sketch.select(1);
        frame = frameOf(canvas);
        QVERIFY(frame.pixelColor(across, edgeRow(frame)).red() <= faint);
    }

    void twoEdgesBetweenTheSameNodesSideBySide() {
        Sketch sketch;
        GraphCanvas canvas;
        // Two, one each way, and a third nowhere near them.
        twoAndEdges(&sketch, {edgeOf(0, 1, {}), edgeOf(1, 0, {})});
        look(canvas, sketch);
        QVERIFY(!canvas.sideBySide());
        // As it always was: one over the other.
        QCOMPARE(runsAcross(frameOf(canvas), across).size(), 1);
        canvas.setSideBySide(true);
        const QList<QPair<int, int>> runs = runsAcross(frameOf(canvas), across);
        QCOMPARE(runs.size(), 2);
        // Either side of where the one line was, as far each way.
        const double middle = canvas.pointOf(1).y();
        QVERIFY(std::abs((runs.at(0).first + runs.at(0).second) / 2.0 - middle - (middle - (runs.at(1).first + runs.at(1).second) / 2.0))
                < 2.5);
        // Ends where it was: the edges still meet the nodes.
        QCOMPARE(canvas.nodeAt(canvas.pointOf(1).x(), canvas.pointOf(1).y()), 1);
    }

    // --- What an owner may draw besides ---

    void aGuideIsACircleOfThePictureWithItsLabel() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        const double zoom = canvas.zoom();
        sketch.put({{.centre = QPointF(0, 0), .radius = 300, .label = "Two steps", .color = "green"}}, {});
        // The whole picture is brought into view, the guide too.
        canvas.fit(false);
        QVERIFY(canvas.zoom() < zoom);
        const QImage frame = frameOf(canvas);
        const QPointF middle = canvas.pointOf(2);
        const QColor on = frame.pixelColor((middle + QPointF(300 * canvas.zoom(), 0)).toPoint());
        QVERIFY(on.green() > 0 && on.red() == 0 && on.blue() == 0);
        // Its label stands at its top.
        QCOMPARE(canvas.labelsWritten().size(), 1);
        QVERIFY(canvas.labelsWritten().first().contains(middle - QPointF(0, 300 * canvas.zoom())));
        // It goes with the nodes as the view pans.
        canvas.panBy(25, 0);
        frameOf(canvas);
        QVERIFY(canvas.labelsWritten().first().contains(canvas.pointOf(2) - QPointF(0, 300 * canvas.zoom())));
    }

    void aGuidesLabelMovesOffANodeAtItsTop() {
        // A node right where the guide's label would go: at the circle's top.
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[0].at = QPointF(0, -100);
        Sketch sketch;
        sketch.show(nodes, chain);
        sketch.put({{.centre = QPointF(0, 0), .radius = 100, .label = "One step", .color = {}}}, {});
        GraphCanvas canvas;
        look(canvas, sketch);
        frameOf(canvas);
        QCOMPARE(canvas.labelsWritten().size(), 1);
        const QRectF label = canvas.labelsWritten().first();
        const QPointF node = canvas.pointOf(1);
        QVERIFY(!label.intersects(QRectF(node - QPointF(12, 12), QSizeF(24, 24))));
        // Still on the circle, near its top.
        const QPointF middle = canvas.pointOf(2);
        const double radius = 100 * canvas.zoom();
        QVERIFY(std::abs(QLineF(middle, label.center()).length() - radius) < 2);
        QVERIFY(label.center().y() < middle.y() - radius / 2);
    }

    void rimLabelsStayAtTheirSidesAsTheViewMoves() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        sketch.put({}, {{.side = Qt::RightEdge, .name = "Further", .caption = "8 more", .faint = false, .angle = {}},
                        {.side = Qt::TopEdge, .name = "Up", .caption = {}, .faint = false, .angle = {}},
                        {.side = Qt::TopEdge, .name = "Also up", .caption = {}, .faint = false, .angle = {}}});
        frameOf(canvas);
        const QList<QRectF> first = canvas.labelsWritten();
        QCOMPARE(first.size(), 3);
        // Two on the top share it, one each side of its middle; the other at the right.
        const QRectF view(0, 0, 600, 400);
        for (const QRectF &box : first)
            QVERIFY(view.contains(box));
        QVERIFY(first.at(0).top() < 12 && first.at(1).top() < 12);
        QVERIFY(first.at(0).right() < 300 && first.at(1).left() > 300);
        QVERIFY(first.at(2).right() > 588 && first.at(2).height() > 30);
        canvas.panBy(40, 30);
        canvas.zoomBy(2);
        frameOf(canvas);
        QCOMPARE(canvas.labelsWritten(), first);
    }

    void aNameIsLeftOutRatherThanWrittenOverALabel() {
        // A node just under the top's middle, whose name would be where the
        // top's label is.
        QList<GraphDrawing::Node> nodes{nodeAt(1, "Under the label", 0, true), nodeAt(2, "Far", 0, true)};
        nodes[0].at = QPointF(0, -100);
        nodes[1].at = QPointF(0, 100);
        Sketch sketch;
        sketch.show(nodes, {});
        GraphCanvas canvas;
        look(canvas, sketch);
        canvas.panBy(0, -(canvas.pointOf(1).y() - 6));
        frameOf(canvas);
        QVERIFY(canvas.namesWritten().contains(1));
        sketch.put({}, {{.side = Qt::TopEdge, .name = "Above", .caption = "3 more", .faint = false, .angle = {}}});
        frameOf(canvas);
        QVERIFY(!canvas.namesWritten().contains(1));
        // Nor even when it is selected: the owner's words come first.
        sketch.select(1);
        frameOf(canvas);
        QVERIFY(!canvas.namesWritten().contains(1));
    }

    void namesKeepClearOfEachOtherAndOfTheOwnersWords() {
        // A crowd: forty nodes close together, guides through them, and
        // labels on every side.
        QList<GraphDrawing::Node> nodes;
        for (int k = 0; k < 40; ++k) {
            GraphDrawing::Node node = nodeAt(k + 1, QString("Node number %1").arg(k), 0, true);
            node.at = QPointF((k % 8) * 40 - 140, (k / 8) * 35 - 70);
            node.caption = k % 3 == 0 ? "a second line" : QString();
            nodes << node;
        }
        Sketch sketch;
        sketch.show(nodes, {});
        sketch.put({{.centre = QPointF(0, 0), .radius = 60, .label = "Near", .color = {}},
                    {.centre = QPointF(0, 0), .radius = 120, .label = "Further", .color = {}}},
                   {{.side = Qt::TopEdge, .name = "North", .caption = "4 more", .faint = false, .angle = {}},
                    {.side = Qt::BottomEdge, .name = "South", .caption = {}, .faint = false, .angle = {}},
                    {.side = Qt::LeftEdge, .name = "West", .caption = "1 more", .faint = false, .angle = {}},
                    {.side = Qt::RightEdge, .name = "East", .caption = {}, .faint = false, .angle = {}}});
        GraphCanvas canvas;
        look(canvas, sketch);
        for (const qint64 selected : {0, 20}) {
            sketch.select(selected);
            frameOf(canvas);
            const QList<QRectF> labels = canvas.labelsWritten();
            QCOMPARE(labels.size(), 6);
            const QList<QRectF> names = canvas.namesWritten().values();
            QVERIFY(!names.isEmpty());
            for (qsizetype a = 0; a < names.size(); ++a) {
                for (qsizetype b = a + 1; b < names.size(); ++b)
                    QVERIFY(!names.at(a).intersects(names.at(b)));
                for (const QRectF &label : labels)
                    QVERIFY(!names.at(a).intersects(label));
            }
        }
    }

    // --- What a graph pane draws over the canvas no more (#6) ---

    void withoutSteppingBackASelectionDimsNothing() {
        // Edges with no kind, so that nothing is written on them (#5).
        const QList<GraphDrawing::Edge> unsaid{edgeOf(0, 1, {}), edgeOf(1, 2, {}, true)};
        Sketch sketch;
        sketch.show(threeInARow(true), unsaid);
        GraphCanvas canvas;
        look(canvas, sketch);
        QVERIFY(canvas.stepBack());
        const QImage none = frameOf(canvas);
        const QPoint far = canvas.pointOf(3).toPoint();
        // Selected, the first steps the third back: it is not beside it.
        sketch.select(1);
        const QImage stepped = frameOf(canvas);
        QVERIFY(stepped.pixelColor(far).green() < none.pixelColor(far).green());
        canvas.setStepBack(false);
        const QImage kept = frameOf(canvas);
        QCOMPARE(kept.pixelColor(far), none.pixelColor(far));
        // The edge away from the selection is as quiet as with nothing
        // selected: sampled short of its middle, where the canvas puts a plate
        // for what an edge is when nothing is selected.
        const int y = canvas.pointOf(2).toPoint().y();
        const int from = canvas.pointOf(2).toPoint().x() + 20;
        const int to = int((canvas.pointOf(2).x() + canvas.pointOf(3).x()) / 2) - 20;
        QCOMPARE(alongEdge(kept, y, from, to), alongEdge(none, y, from, to));
        // The selection is still ringed in the accent.
        const QPoint ring = canvas.pointOf(1).toPoint() + QPoint(0, -int(canvas.radiusOf(1)) - 4);
        QVERIFY(kept.pixelColor(ring).red() > 128 && kept.pixelColor(ring).green() > 128 && kept.pixelColor(ring).blue() < 80);
        // A faint node is still stepped back: that is its owner's word.
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[2].faint = true;
        sketch.show(nodes, unsaid);
        sketch.select(1);
        QVERIFY(frameOf(canvas).pixelColor(far).green() < none.pixelColor(far).green());
    }

    void aNodesRadiusIsWhereItIsFound() {
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[1].scale = 2;
        Sketch sketch;
        sketch.show(nodes, chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        canvas.zoomBy(1.5, 300, 200);
        for (const qint64 id : {1, 2, 3}) {
            const double radius = canvas.radiusOf(id);
            const QPointF at = canvas.pointOf(id);
            QVERIFY(radius > 3);
            QCOMPARE(canvas.nodeAt(at.x() + radius - 0.5, at.y(), 0), id);
            QCOMPARE(canvas.nodeAt(at.x() + radius + 0.5, at.y(), 0), 0);
        }
        QCOMPARE(canvas.radiusOf(9), 0.0);
    }

    void aMarkIsWrittenInsideTheDisc() {
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[0].scale = 3;
        nodes[1].scale = 3;
        nodes[1].mark = "8A";
        Sketch sketch;
        sketch.show(nodes, {});
        GraphCanvas canvas;
        look(canvas, sketch);
        const QImage frame = frameOf(canvas);
        // Inside the disc, pixels not of its fill: the mark, in the ink that
        // reads on blue (white here). A disc with none is its fill throughout.
        const auto inked = [&frame, &canvas](qint64 id) {
            const QPointF at = canvas.pointOf(id);
            const double inside = canvas.radiusOf(id) * 0.6;
            int count = 0;
            for (int y = int(at.y() - inside); y <= int(at.y() + inside); ++y)
                for (int x = int(at.x() - inside); x <= int(at.x() + inside); ++x)
                    if (frame.pixelColor(x, y).red() > 128)
                        ++count;
            return count;
        };
        QCOMPARE(inked(1), 0);
        QVERIFY2(inked(2) > 10, qPrintable(QString::number(inked(2))));
    }

    void aRimLabelMayBeFaintOrAtAnAngle() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        const auto brightest = [&canvas](const QImage &frame) {
            const QRect box = canvas.labelsWritten().first().toAlignedRect() & frame.rect();
            int most = 0;
            for (int y = box.top(); y <= box.bottom(); ++y)
                for (int x = box.left(); x <= box.right(); ++x)
                    most = std::max(most, frame.pixelColor(x, y).red());
            return most;
        };
        sketch.put({}, {{.side = Qt::RightEdge, .name = "Further", .caption = {}, .faint = false, .angle = {}}});
        const int full = brightest(frameOf(canvas));
        sketch.put({}, {{.side = Qt::RightEdge, .name = "Further", .caption = {}, .faint = true, .angle = {}}});
        const int pale = brightest(frameOf(canvas));
        QVERIFY2(pale < full * 0.7, qPrintable(QString("%1 %2").arg(pale).arg(full)));

        // By an angle, clockwise from the top: up and to the right is the
        // top right corner, down is the bottom's middle; the side is not asked.
        sketch.put({}, {{.side = Qt::LeftEdge, .name = "Up right", .caption = {}, .faint = false, .angle = 45.0},
                        {.side = Qt::LeftEdge, .name = "Down", .caption = "2 more", .faint = false, .angle = 180.0}});
        frameOf(canvas);
        const QList<QRectF> boxes = canvas.labelsWritten();
        QCOMPARE(boxes.size(), 2);
        const QRectF view(0, 0, 600, 400);
        QVERIFY(view.contains(boxes.at(0)) && view.contains(boxes.at(1)));
        QVERIFY(boxes.at(0).center().x() > 400 && boxes.at(0).top() < 12);
        QVERIFY(std::abs(boxes.at(1).center().x() - 300) < 1 && boxes.at(1).bottom() > 388);
        canvas.panBy(40, 30);
        frameOf(canvas);
        QCOMPARE(canvas.labelsWritten(), boxes);
    }

    void theViewSaysOnceWhenWhatIsOnScreenMoved() {
        Sketch sketch;
        sketch.show(threeInARow(true), chain);
        GraphCanvas canvas;
        look(canvas, sketch);
        canvas.panBy(10, 0); // no longer following the whole graph
        QSignalSpy view(&canvas, &GraphCanvas::viewChanged);
        // When it is said, what is on screen is whole: every node is found where it is drawn.
        bool whole = true;
        connect(&canvas, &GraphCanvas::viewChanged, this, [&] {
            for (const qint64 id : {1, 2, 3})
                whole = whole && canvas.nodeAt(canvas.pointOf(id).x(), canvas.pointOf(id).y(), 0) == id;
        });
        // The drawing moving, three times in a row: said after, once.
        emit sketch.moved();
        emit sketch.moved();
        emit sketch.changed();
        QCOMPARE(view.count(), 0);
        QTRY_COMPARE(view.count(), 1);
        QTest::qWait(20);
        QCOMPARE(view.count(), 1);
        // A new graph laid out while the view is its owner's.
        QList<GraphDrawing::Node> nodes = threeInARow(true);
        nodes[2].at = QPointF(150, 40);
        sketch.show(nodes, chain);
        QTRY_COMPARE(view.count(), 2);
        // The canvas resized.
        canvas.setSize(QSizeF(500, 300));
        QTRY_COMPARE(view.count(), 3);
        // Panning says so at once, as it always has.
        canvas.panBy(5, 5);
        QCOMPARE(view.count(), 4);
        QVERIFY(whole);
    }

    // --- The keyboard ---

    void theKeyboardWalksTheEdgesFirst() {
        // One in the middle, an edge to the far right, and a nearer node to
        // the right that no edge leads to.
        QList<GraphDrawing::Node> nodes{nodeAt(1, "Middle", 0, true), nodeAt(2, "Far", 200, true), nodeAt(3, "Near", 60, true),
                                        nodeAt(4, "Left", -80, true)};
        nodes[2].at = QPointF(60, 20);
        Sketch sketch;
        sketch.show(nodes, {edgeOf(0, 1, "follows")});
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
