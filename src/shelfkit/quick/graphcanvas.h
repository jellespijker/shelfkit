#pragma once

#include <QColor>
#include <QHash>
#include <QPainterPath>
#include <QPointer>
#include <QQuickPaintedItem>
#include <QVariantAnimation>
#include <QVariantMap>

#include "shelfkit/quick/graphdrawing.h"

namespace shelfkit {

// What the canvas draws with, for whatever else draws a node's disc (a
// legend, a mark on a page) and must come out the same.
namespace GraphPaint {
// A color by its name in a theme: "foreground" is the ink, any other name is
// looked up in the palette, and one the palette hasn't got is muted.
[[nodiscard]] QColor color(const QString &name, const QVariantMap &palette, const QColor &foreground, const QColor &background);
[[nodiscard]] double luminance(const QColor &color) noexcept;
// Whichever of two inks reads better on a fill.
[[nodiscard]] QColor inkOn(const QColor &fill, const QColor &dark, const QColor &light);
// A node: a disc with the drawing of its kind in it (on a 24 by 24 grid)
// when it is large enough to be told; an empty drawing leaves it out.
// A mark, when there is one, is written there instead of the drawing, in the ink.
void disc(QPainter *painter, const QPointF &middle, double radius, const QPainterPath &glyph, const QColor &fill, const QColor &ink,
          const QString &mark = {});
// A node drawn outlined: a ring of its color around the background, and the
// drawing of its kind in that color.
void outline(QPainter *painter, const QPointF &middle, double radius, const QPainterPath &glyph, const QColor &color,
             const QColor &background, const QString &mark = {});
} // namespace GraphPaint

// A graph as a picture: nodes as discs, edges as lines, drawn
// by one painter into one item.
//
// It is painted rather than built out of items or scene-graph nodes because
// what makes a graph readable is decided per frame: which of two thousand
// names fit without running into each other at this zoom, which edges say
// what they are, what is dimmed around the selection. That is a few loops
// over plain arrays here, with everything outside the view skipped, and no
// objects to create or keep in step. Panning and zooming only change two
// numbers and paint again.
class GraphCanvas : public QQuickPaintedItem {
    Q_OBJECT
    // What is drawn.
    Q_PROPERTY(GraphDrawing *drawing READ drawing WRITE setDrawing NOTIFY drawingChanged)
    // The theme: its palette by name, and the three colors everything is drawn in.
    Q_PROPERTY(QVariantMap colors READ colors WRITE setColors NOTIFY lookChanged)
    Q_PROPERTY(QColor foreground READ foreground WRITE setForeground NOTIFY lookChanged)
    Q_PROPERTY(QColor background READ background WRITE setBackground NOTIFY lookChanged)
    Q_PROPERTY(QColor accent READ accent WRITE setAccent NOTIFY lookChanged)
    // Screen pixels per unit of the layout.
    Q_PROPERTY(double zoom READ zoom NOTIFY viewChanged)
    // The node under the pointer, or 0.
    Q_PROPERTY(qint64 hovered READ hovered WRITE setHovered NOTIFY hoveredChanged)
    // Whether two edges between the same nodes are drawn side by side, not
    // one over the other. Off, as it always was, until an owner asks.
    Q_PROPERTY(bool sideBySide READ sideBySide WRITE setSideBySide NOTIFY lookChanged)
    // Whether a selection steps back the nodes and edges not beside it. On,
    // as it always was; an owner that steps nodes back itself (Node::faint)
    // turns it off, and the selection is then only ringed and its edges lit.
    Q_PROPERTY(bool stepBack READ stepBack WRITE setStepBack NOTIFY lookChanged)

public:
    explicit GraphCanvas(QQuickItem *parent = nullptr);

    GraphDrawing *drawing() const { return m_drawing; }
    void setDrawing(GraphDrawing *drawing);
    QVariantMap colors() const noexcept { return m_colors; }
    void setColors(const QVariantMap &colors);
    QColor foreground() const noexcept { return m_foreground; }
    void setForeground(const QColor &color);
    QColor background() const noexcept { return m_background; }
    void setBackground(const QColor &color);
    QColor accent() const noexcept { return m_accent; }
    void setAccent(const QColor &color);
    double zoom() const noexcept { return m_zoom; }
    qint64 hovered() const noexcept { return m_hovered; }
    void setHovered(qint64 node);
    bool sideBySide() const noexcept { return m_sideBySide; }
    void setSideBySide(bool apart);
    bool stepBack() const noexcept { return m_stepBack; }
    void setStepBack(bool step);
    // What the last frame took to paint, in milliseconds of the painting thread's work (ThreadClock).
    Q_INVOKABLE double paintTime() const { return m_paintTime; }

    // The color a node of that color's name is drawn in, in this theme (GraphPaint::color).
    [[nodiscard]] QColor colorOf(const QString &name) const;

    void paint(QPainter *painter) override;
    // Where the last frame wrote each node's name, by its id, and the owner's
    // own labels (the guides' and the rim's): what was named, and what was
    // left out for want of room.
    [[nodiscard]] const QHash<qint64, QRectF> &namesWritten() const noexcept { return m_namesWritten; }
    [[nodiscard]] const QList<QRectF> &labelsWritten() const noexcept { return m_labelsWritten; }

    // The node at a point of the item, or 0; `reach` widens the nodes for a finger.
    Q_INVOKABLE qint64 nodeAt(double x, double y, double reach = 4) const;
    // Where a node is in the item.
    Q_INVOKABLE QPointF pointOf(qint64 node) const;
    // How large a node is drawn, as the radius of its disc in the item's
    // pixels at this zoom; 0 for a node not drawn.
    Q_INVOKABLE double radiusOf(qint64 node) const;
    Q_INVOKABLE void panBy(double dx, double dy);
    // Zooms about a point of the item; about its middle when none is given.
    Q_INVOKABLE void zoomBy(double factor, double x = -1, double y = -1);
    // Brings the whole graph into view, and keeps it there while it settles.
    Q_INVOKABLE void fit(bool glide = true);
    // Moves the view just enough to have a node well inside it.
    Q_INVOKABLE void reveal(qint64 node);

signals:
    void drawingChanged();
    void lookChanged();
    // Where things are on screen changed: a pan, a zoom, the item's size, or
    // the drawing's nodes moving or changing. Said once the canvas has caught
    // up with them, at once for a pan or a zoom and on the next turn of the
    // event loop for the rest (several of them then said once), so that
    // whatever asks pointOf() or radiusOf() then is told what is drawn.
    void viewChanged();
    void hoveredChanged();

protected:
    void geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) override;

private:
    struct Name {
        QString text;
        double width = 0;
    };
    // What one frame works out once and its parts share (graphcanvas.cpp).
    struct Frame;
    void edgeLines(Frame &frame) const;
    void paintGuides(QPainter *painter, const Frame &frame) const;
    void paintEdges(QPainter *painter, const Frame &frame) const;
    void paintNodes(QPainter *painter, const Frame &frame) const;
    void takeFixedText(QPainter *painter, Frame &frame);
    void paintNames(QPainter *painter, Frame &frame);
    void paintRelations(QPainter *painter, Frame &frame) const;
    QPointF toScreen(const QPointF &world) const;
    double radiusAt(int row) const;
    // viewChanged(), on the next turn of the event loop, once.
    void viewMoved();
    void measure();
    void follow();
    void moveTo(const QPointF &centre, double zoom, bool glide);

    QPointer<GraphDrawing> m_drawing;
    QVariantMap m_colors;
    QColor m_foreground{Qt::white}, m_background{Qt::black}, m_accent{Qt::yellow};
    // The point of the layout in the middle of the item, and the scale.
    QPointF m_centre;
    double m_zoom = 1;
    // Whether the view keeps the whole graph in sight; until the user moves it.
    bool m_following = true;
    QVariantAnimation m_glide;
    QPointF m_glideFrom, m_glideTo;
    double m_zoomFrom = 1, m_zoomTo = 1;
    qint64 m_hovered = 0;
    // What is written: each node's name and caption, each edge's kind.
    QList<Name> m_names, m_captions, m_relations;
    double m_paintTime = 0;
    bool m_sideBySide = false;
    bool m_stepBack = true;
    bool m_viewMoved = false;
    QHash<qint64, QRectF> m_namesWritten;
    QList<QRectF> m_labelsWritten;
};

} // namespace shelfkit
