#pragma once

#include <QList>
#include <QObject>
#include <QPainterPath>
#include <QPointF>
#include <QString>
#include <QTimer>
#include <optional>

#include "shelfkit/core/graphlayout.h"

// A graph as the canvas draws it: nodes, the edges among them, and where
// each node is. This is all the canvas and the layout know of a graph; what
// a node stands for, where it is kept and how it came to be are its owner's,
// who says them in these plain terms (GLOSSARY.md). On screen a node and an
// edge go by the owner's own words.
//
// The drawing lays its nodes out itself (layOut), a few milliseconds at a
// time between frames. A node its owner gave a place starts from it, and
// one that is also fixed stays there: an owner that places every node gets
// the picture, the panning and the pointing with nothing moving.
namespace shelfkit {

class GraphDrawing : public QObject {
    Q_OBJECT

public:
    struct Node {
        qint64 id = 0;
        // The owner's name for what sort of node it is; only compared here.
        QString kind;
        QString name;
        // Its color, by its name in the theme's palette ("blue", …), or
        // "foreground" for the window's ink. A name the palette hasn't got is
        // drawn muted. A name rather than a color, so that the picture
        // follows the theme without its owner knowing of one.
        QString color;
        // A second, smaller line under the name; empty for none.
        QString caption;
        // How many edges it has, which is how large it is drawn.
        int degree = 0;
        // Stands around the others, outside them, drawn smaller and paler.
        bool outer = false;
        // Where it starts from when the picture is laid out, when its owner
        // knows; and whether it then stays exactly there.
        std::optional<QPointF> at;
        bool fixed = false;
        // Drawn as a ring in its color around the background, not a disc.
        bool outlined = false;
        // Stepped back, as the nodes away from a selection are, whatever is selected.
        bool faint = false;
        // How much larger than its edges make it it is drawn (a centre, say); 0.25 to 4.
        double scale = 1;
        // A few characters written inside the disc, in the ink that reads on
        // its color, in place of its kind's drawing; empty for none.
        QString mark;
    };
    // How an edge's line is drawn. By default solid, or dashed for an edge
    // that joins two parts or reaches an outer node.
    enum class Line { Default, Solid, Dashed, DashDotted, Dotted };
    struct Edge {
        int from = 0, to = 0; // rows of nodes()
        // The owner's name for the edge, written on it.
        QString kind;
        // Joins two parts rather than belonging to one: drawn dashed, in the accent.
        bool across = false;
        // Its color by its name in the palette, as a node's; empty for the
        // ink (or the accent, when it joins two parts).
        QString color;
        // How wide it is drawn, in pixels; 0 for the usual.
        double width = 0;
        Line line = Line::Default;
        // Stepped back: paler, and never lit by a selection.
        bool faint = false;
    };
    // A circle the owner draws on the picture, with a label at its top: a
    // distance from a centre, say. It goes with the nodes as the view pans
    // and zooms; no node is it.
    struct Guide {
        QPointF centre;
        double radius = 0; // in the layout's units, as positions are
        QString label;
        // By its name in the palette; empty for the ink.
        QString color;
    };
    // Words at an edge of the view, which stay there as it pans and zooms:
    // what lies beyond that side, say. Several on one side share it evenly.
    struct RimLabel {
        Qt::Edge side = Qt::TopEdge;
        QString name;
        // A second, smaller line under it ("8 more"); empty for none.
        QString caption;
        // Paler, as what is further off.
        bool faint = false;
        // Where it is instead of a side: in degrees clockwise from the top
        // of the view (90 is the right), as far out from the middle that way
        // as it fits. Labels at angles don't share a side.
        std::optional<double> angle;
    };

    explicit GraphDrawing(QObject *parent = nullptr);

    [[nodiscard]] virtual const QList<Node> &nodes() const = 0;
    [[nodiscard]] virtual const QList<Edge> &edges() const = 0;
    // The row of a node by its id, or -1.
    [[nodiscard]] virtual int rowOf(qint64 node) const = 0;
    // The rows one edge away from a row.
    [[nodiscard]] virtual const QList<int> &beside(int row) const = 0;
    // The node that is selected, and the one the picture is around; 0 for none.
    [[nodiscard]] virtual qint64 selected() const = 0;
    [[nodiscard]] virtual qint64 around() const = 0;
    // The small drawing that tells a kind from the others of its colour, on
    // a 24 by 24 grid.
    [[nodiscard]] virtual const QPainterPath &glyph(const QString &kind) const = 0;
    // What is drawn besides the nodes and the edges; none unless the owner
    // has some. A change to them is said by changed(), as one to the nodes.
    [[nodiscard]] virtual const QList<Guide> &guides() const;
    [[nodiscard]] virtual const QList<RimLabel> &rimLabels() const;

    // Where each node is, by its row.
    [[nodiscard]] const QList<QPointF> &positions() const noexcept { return m_layout.positions(); }
    [[nodiscard]] bool settling() const { return m_settle.isActive(); }
    // Lays the picture out to the end at once, for tests and screenshots.
    void settleNow();

    // Where the keyboard goes from a node: the nearest along an edge towards
    // "left", "right", "up" or "down" of it, or any node that way when no
    // edge leads there, so no part of the picture is out of the keyboard's
    // reach. From no node (0, or one not drawn) it is the one the picture is
    // around, else the best connected. 0 when there is nowhere to go. The
    // owner selects what it is given, or not.
    [[nodiscard]] Q_INVOKABLE qint64 toward(qint64 from, const QString &direction) const;

signals:
    // What is drawn changed: the nodes, the edges.
    void changed();
    void selectedChanged();
    // Nodes moved, while the picture settles.
    void moved();
    void settlingChanged();
    // A whole other graph is drawn: the canvas should bring it all into view again.
    void reframed();

protected:
    // Lays nodes() and edges() out anew, `aspect` times wider than tall
    // (GraphLayout::start). A small graph is laid out before it is first
    // seen; a large one goes on settling between frames.
    void layOut(double aspect);

private:
    GraphLayout m_layout;
    QTimer m_settle;
};

} // namespace shelfkit
