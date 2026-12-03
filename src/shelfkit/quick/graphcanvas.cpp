#include "shelfkit/quick/graphcanvas.h"

#include <QFontMetricsF>
#include <QGuiApplication>
#include <QPainter>
#include <algorithm>
#include <cmath>
#include <map>
#include <numbers>
#include <optional>
#include <ranges>
#include <tuple>

#include "shelfkit/core/threadclock.h"

namespace shelfkit {

namespace {

constexpr double smallest = 0.04, largest = 6;

[[nodiscard]] QColor mixed(const QColor &a, const QColor &b, double share) {
    return QColor::fromRgbF(a.redF() + (b.redF() - a.redF()) * share, a.greenF() + (b.greenF() - a.greenF()) * share,
                            a.blueF() + (b.blueF() - a.blueF()) * share);
}

using GraphPaint::luminance;

[[nodiscard]] QColor faint(QColor color, double alpha) {
    color.setAlphaF(alpha);
    return color;
}

[[nodiscard]] QString shortened(const QString &text, int most) {
    return text.size() > most ? text.left(most - 1).trimmed() + QChar(0x2026) : text;
}

// What part of the view is taken, so that no name is written over a node
// or over another name: boxes kept by the cells of a coarse grid they
// touch, which makes asking about one box a matter of a few others.
class Taken {
public:
    Taken(double width, double height) : m_across(int(width / cell) + 1), m_down(int(height / cell) + 1), m_cells(m_across * m_down) {}

    [[nodiscard]] bool free(const QRectF &box) const {
        bool free = true;
        each(box, [&free, &box](const QList<QRectF> &boxes) {
            free = free && std::ranges::none_of(boxes, [&box](const QRectF &other) { return other.intersects(box); });
        });
        return free;
    }
    void take(const QRectF &box) {
        each(box, [&box](QList<QRectF> &boxes) { boxes << box; });
        ++m_count;
    }
    [[nodiscard]] int count() const noexcept { return m_count; }

private:
    static constexpr double cell = 72;
    template <typename Cells, typename Visit> static void walk(Cells &cells, int across, int down, const QRectF &box, Visit visit) {
        const int left = std::clamp(int(box.left() / cell), 0, across - 1), right = std::clamp(int(box.right() / cell), 0, across - 1);
        const int top = std::clamp(int(box.top() / cell), 0, down - 1), bottom = std::clamp(int(box.bottom() / cell), 0, down - 1);
        for (int y = top; y <= bottom; ++y)
            for (int x = left; x <= right; ++x)
                visit(cells[y * across + x]);
    }
    template <typename Visit> void each(const QRectF &box, Visit visit) const { walk(m_cells, m_across, m_down, box, visit); }
    template <typename Visit> void each(const QRectF &box, Visit visit) { walk(m_cells, m_across, m_down, box, visit); }

    int m_across, m_down;
    QList<QList<QRectF>> m_cells;
    int m_count = 0;
};

[[nodiscard]] QFont fontOf(int pixels) {
    QFont font = QGuiApplication::font();
    font.setPixelSize(pixels);
    return font;
}

} // namespace

namespace GraphPaint {

QColor color(const QString &name, const QVariantMap &palette, const QColor &foreground, const QColor &background) {
    if (name == "foreground")
        return foreground;
    const auto color = palette.value(name).value<QColor>();
    return color.isValid() ? color : mixed(foreground, background, 0.45);
}

double luminance(const QColor &color) noexcept { return .2126 * color.redF() + .7152 * color.greenF() + .0722 * color.blueF(); }

QColor inkOn(const QColor &fill, const QColor &dark, const QColor &light) {
    return std::abs(luminance(fill) - luminance(dark)) > std::abs(luminance(fill) - luminance(light)) ? dark : light;
}

namespace {

// What goes inside a disc: the mark, as large as fits across it, or else the
// drawing of its kind. Below a size either is a smudge, and the color alone
// says the kind.
void inside(QPainter *painter, const QPointF &middle, double radius, const QPainterPath &glyph, const QColor &ink, const QString &mark) {
    if (radius < 6.5)
        return;
    if (!mark.isEmpty()) {
        QFont font = QGuiApplication::font();
        font.setWeight(QFont::DemiBold);
        double pixels = radius * 0.9;
        font.setPixelSize(std::max(1, int(pixels)));
        const double wide = QFontMetricsF(font).horizontalAdvance(mark);
        if (wide > radius * 1.5)
            pixels *= radius * 1.5 / wide;
        if (pixels < 6)
            return;
        font.setPixelSize(int(pixels));
        painter->save();
        painter->setFont(font);
        painter->setPen(ink);
        painter->drawText(QRectF(middle.x() - radius, middle.y() - radius, radius * 2, radius * 2), Qt::AlignCenter, mark);
        painter->restore();
        return;
    }
    if (glyph.isEmpty())
        return;
    const double scale = radius * 1.24 / 24;
    painter->save();
    painter->translate(middle);
    painter->scale(scale, scale);
    painter->translate(-12, -12);
    painter->setBrush(Qt::NoBrush);
    painter->setPen(QPen(ink, std::max(1.9, 1.25 / scale), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
    painter->drawPath(glyph);
    painter->restore();
}

} // namespace

void disc(QPainter *painter, const QPointF &middle, double radius, const QPainterPath &glyph, const QColor &fill, const QColor &ink,
          const QString &mark) {
    painter->setPen(Qt::NoPen);
    painter->setBrush(fill);
    painter->drawEllipse(middle, radius, radius);
    inside(painter, middle, radius, glyph, ink, mark);
}

void outline(QPainter *painter, const QPointF &middle, double radius, const QPainterPath &glyph, const QColor &color,
             const QColor &background, const QString &mark) {
    const double stroke = std::max(1.5, radius * 0.18);
    painter->setPen(QPen(color, stroke));
    painter->setBrush(background);
    painter->drawEllipse(middle, radius - stroke / 2, radius - stroke / 2);
    inside(painter, middle, radius, glyph, color, mark);
}

} // namespace GraphPaint

GraphCanvas::GraphCanvas(QQuickItem *parent) : QQuickPaintedItem(parent) {
    setAntialiasing(true);
    // Where a glide was headed may be out of date by the time it gets
    // there: the graph went on settling, the view changed size.
    connect(&m_glide, &QVariantAnimation::finished, this, &GraphCanvas::follow);
    m_glide.setDuration(220);
    m_glide.setEasingCurve(QEasingCurve::OutCubic);
    m_glide.setStartValue(0.0);
    m_glide.setEndValue(1.0);
    connect(&m_glide, &QVariantAnimation::valueChanged, this, [this](const QVariant &value) {
        const double done = value.toDouble();
        m_centre = m_glideFrom + (m_glideTo - m_glideFrom) * done;
        // Zoom is felt in ratios, so it is eased as one.
        m_zoom = m_zoomFrom * std::pow(m_zoomTo / m_zoomFrom, done);
        emit viewChanged();
        update();
    });
}

void GraphCanvas::setDrawing(GraphDrawing *drawing) {
    if (drawing == m_drawing)
        return;
    if (m_drawing)
        m_drawing->disconnect(this);
    m_drawing = drawing;
    if (m_drawing) {
        connect(m_drawing, &GraphDrawing::changed, this, [this] {
            measure();
            update();
            viewMoved();
        });
        connect(m_drawing, &GraphDrawing::moved, this, [this] {
            follow();
            update();
            viewMoved();
        });
        connect(m_drawing, &GraphDrawing::selectedChanged, this, [this] { update(); });
        connect(m_drawing, &GraphDrawing::reframed, this, [this] { fit(m_zoom != 1 || !m_centre.isNull()); });
    }
    measure();
    fit(false);
    emit drawingChanged();
}

void GraphCanvas::setColors(const QVariantMap &colors) {
    if (colors == m_colors)
        return;
    m_colors = colors;
    emit lookChanged();
    update();
}

void GraphCanvas::setForeground(const QColor &color) {
    if (color == m_foreground)
        return;
    m_foreground = color;
    emit lookChanged();
    update();
}

void GraphCanvas::setBackground(const QColor &color) {
    if (color == m_background)
        return;
    m_background = color;
    emit lookChanged();
    update();
}

void GraphCanvas::setAccent(const QColor &color) {
    if (color == m_accent)
        return;
    m_accent = color;
    emit lookChanged();
    update();
}

void GraphCanvas::setHovered(qint64 node) {
    if (node == m_hovered)
        return;
    m_hovered = node;
    emit hoveredChanged();
    update();
}

void GraphCanvas::setSideBySide(bool apart) {
    if (apart == m_sideBySide)
        return;
    m_sideBySide = apart;
    emit lookChanged();
    update();
}

void GraphCanvas::setStepBack(bool step) {
    if (step == m_stepBack)
        return;
    m_stepBack = step;
    emit lookChanged();
    update();
}

void GraphCanvas::geometryChange(const QRectF &newGeometry, const QRectF &oldGeometry) {
    QQuickPaintedItem::geometryChange(newGeometry, oldGeometry);
    if (newGeometry.size() != oldGeometry.size()) {
        follow();
        viewMoved();
    }
}

void GraphCanvas::viewMoved() {
    if (m_viewMoved)
        return;
    m_viewMoved = true;
    QMetaObject::invokeMethod(
        this,
        [this] {
            m_viewMoved = false;
            emit viewChanged();
        },
        Qt::QueuedConnection);
}

QPointF GraphCanvas::toScreen(const QPointF &world) const { return (world - m_centre) * m_zoom + QPointF(width() / 2, height() / 2); }

// A node is as large as it is connected, so the hubs of a graph are the
// first thing seen; on screen it never shrinks to nothing nor grows past
// a button.
double GraphCanvas::radiusAt(int row) const {
    const GraphDrawing::Node &node = m_drawing->nodes().at(row);
    const double world = 7 + 2.4 * std::sqrt(static_cast<double>(node.degree));
    // An outer node is smaller: it is around the picture, not of it. One
    // its owner scaled is so much larger, or smaller, on any zoom.
    const double scale = std::clamp(node.scale, 0.25, 4.0);
    return std::clamp(std::min(world, 20.0) * m_zoom * (node.outer ? 0.72 : 1.0), 3.0, 30.0) * scale;
}

QColor GraphCanvas::colorOf(const QString &name) const { return GraphPaint::color(name, m_colors, m_foreground, m_background); }

void GraphCanvas::measure() {
    m_names.clear();
    m_captions.clear();
    m_relations.clear();
    if (!m_drawing)
        return;
    const QFontMetricsF names(fontOf(12));
    const QFontMetricsF relations(fontOf(11));
    const QFontMetricsF captions(fontOf(10));
    for (const GraphDrawing::Node &node : m_drawing->nodes()) {
        const QString text = shortened(node.name, 26);
        m_names.append({text, names.horizontalAdvance(text)});
        const QString caption = shortened(node.caption, 30);
        m_captions.append({caption, captions.horizontalAdvance(caption)});
    }
    for (const GraphDrawing::Edge &edge : m_drawing->edges()) {
        const QString text = shortened(edge.kind, 30);
        m_relations.append({text, relations.horizontalAdvance(text)});
    }
}

void GraphCanvas::moveTo(const QPointF &centre, double zoom, bool glide) {
    m_glide.stop();
    if (glide && width() > 0) {
        m_glideFrom = m_centre;
        m_glideTo = centre;
        m_zoomFrom = m_zoom;
        m_zoomTo = zoom;
        m_glide.start();
        return;
    }
    m_centre = centre;
    m_zoom = zoom;
    emit viewChanged();
    update();
}

void GraphCanvas::follow() {
    if (m_following && m_glide.state() != QAbstractAnimation::Running)
        fit(false);
}

void GraphCanvas::fit(bool glide) {
    m_following = true;
    if (!m_drawing || m_drawing->positions().isEmpty() || width() <= 0 || height() <= 0)
        return;
    QRectF box(m_drawing->positions().first(), QSizeF(0, 0));
    for (const QPointF &at : m_drawing->positions())
        box |= QRectF(at, QSizeF(0, 0)).adjusted(-1, -1, 1, 1);
    // The guides are of the picture too.
    for (const GraphDrawing::Guide &guide : m_drawing->guides())
        box |= QRectF(guide.centre, QSizeF(0, 0)).adjusted(-guide.radius, -guide.radius, guide.radius, guide.radius);
    // Room around it for the outermost nodes and the names under them.
    const double across = std::max(1.0, width() - 120), down = std::max(1.0, height() - 84);
    const double zoom = std::clamp(std::min(across / std::max(box.width(), 1.0), down / std::max(box.height(), 1.0)), smallest, 1.5);
    moveTo(box.center() + QPointF(0, 8 / zoom), zoom, glide);
}

void GraphCanvas::panBy(double dx, double dy) {
    m_following = false;
    moveTo(m_centre - QPointF(dx, dy) / m_zoom, m_zoom, false);
}

void GraphCanvas::zoomBy(double factor, double x, double y) {
    m_following = false;
    const QPointF from = (x < 0 || y < 0 ? QPointF(width() / 2, height() / 2) : QPointF(x, y)) - QPointF(width() / 2, height() / 2);
    const double zoom = std::clamp(m_zoom * factor, smallest, largest);
    // The point under the pointer stays under it.
    moveTo(m_centre + from / m_zoom - from / zoom, zoom, x < 0 || y < 0);
}

void GraphCanvas::reveal(qint64 node) {
    const int row = m_drawing ? m_drawing->rowOf(node) : -1;
    if (row < 0 || row >= m_drawing->positions().size())
        return;
    // While the whole graph is kept in view, so is every node of it.
    if (m_following) {
        follow();
        return;
    }
    const QPointF centre = m_glide.state() == QAbstractAnimation::Running ? m_glideTo : m_centre;
    const double zoom = m_glide.state() == QAbstractAnimation::Running ? m_zoomTo : m_zoom;
    const QPointF at = (m_drawing->positions().at(row) - centre) * zoom + QPointF(width() / 2, height() / 2);
    const double edge = std::min({64.0, width() / 4, height() / 4});
    QPointF shift;
    if (at.x() < edge)
        shift.rx() = at.x() - edge;
    if (at.x() > width() - edge)
        shift.rx() = at.x() - (width() - edge);
    if (at.y() < edge)
        shift.ry() = at.y() - edge;
    if (at.y() > height() - edge)
        shift.ry() = at.y() - (height() - edge);
    if (shift.isNull())
        return;
    m_following = false;
    moveTo(centre + shift / zoom, zoom, true);
}

qint64 GraphCanvas::nodeAt(double x, double y, double reach) const {
    if (!m_drawing || m_drawing->positions().size() != m_drawing->nodes().size())
        return 0;
    qint64 found = 0;
    double nearest = 0;
    for (int row = 0; row < m_drawing->nodes().size(); ++row) {
        const QPointF at = toScreen(m_drawing->positions().at(row));
        const double distance = std::hypot(at.x() - x, at.y() - y);
        if (distance <= radiusAt(row) + reach && (found == 0 || distance < nearest)) {
            found = m_drawing->nodes().at(row).id;
            nearest = distance;
        }
    }
    return found;
}

double GraphCanvas::radiusOf(qint64 node) const {
    const int row = m_drawing ? m_drawing->rowOf(node) : -1;
    return row < 0 || row >= m_drawing->positions().size() ? 0 : radiusAt(row);
}

QPointF GraphCanvas::pointOf(qint64 node) const {
    const int row = m_drawing ? m_drawing->rowOf(node) : -1;
    return row < 0 || row >= m_drawing->positions().size() ? QPointF(-1, -1) : toScreen(m_drawing->positions().at(row));
}

struct GraphCanvas::Frame {
    QRectF view;
    int selected = -1, hovered = -1, centre = -1;
    QList<QPointF> at;
    QList<double> radius;
    // Near: the selected node and those beside it. Lit: drawn full, which is
    // every node when nothing is selected or the canvas steps nothing back.
    QList<bool> inView, near, lit;
    // Each edge on screen, set apart from the others between the same two nodes.
    QList<QLineF> lines;
    // What is taken by a node or a word, and by a word alone (paintNames).
    Taken taken, names;
    int nodes = 0;
};

void GraphCanvas::paint(QPainter *painter) {
    const ThreadClock clock;
    m_namesWritten.clear();
    m_labelsWritten.clear();
    if (!m_drawing)
        return;
    const QList<GraphDrawing::Node> &shown = m_drawing->nodes();
    const QList<QPointF> &places = m_drawing->positions();
    const int count = int(shown.size());
    if (places.size() != count || m_names.size() != count || m_captions.size() != count || m_relations.size() != m_drawing->edges().size())
        return;
    painter->setRenderHint(QPainter::Antialiasing);
    Frame frame{.view = QRectF(0, 0, width(), height()),
                .selected = m_drawing->rowOf(m_drawing->selected()),
                .hovered = m_drawing->rowOf(m_hovered),
                .centre = m_drawing->rowOf(m_drawing->around()),
                .at = QList<QPointF>(count),
                .radius = QList<double>(count),
                .inView = QList<bool>(count),
                .near = QList<bool>(count, false),
                .lit = QList<bool>(count, m_drawing->rowOf(m_drawing->selected()) < 0 || !m_stepBack),
                .lines = {},
                .taken = Taken(width(), height()),
                .names = Taken(width(), height()),
                .nodes = 0};
    for (int row = 0; row < count; ++row) {
        frame.at[row] = toScreen(places.at(row));
        frame.radius[row] = radiusAt(row);
        frame.inView[row] = frame.view.adjusted(-40, -40, 40, 40).contains(frame.at.at(row));
    }
    if (frame.selected >= 0) {
        frame.near[frame.selected] = frame.lit[frame.selected] = true;
        for (const int row : m_drawing->beside(frame.selected))
            frame.near[row] = frame.lit[row] = true;
    }
    edgeLines(frame);
    paintGuides(painter, frame);
    paintEdges(painter, frame);
    paintNodes(painter, frame);
    takeFixedText(painter, frame);
    paintNames(painter, frame);
    paintRelations(painter, frame);
    m_paintTime = clock.milliseconds();
}

// Each edge as a line on screen. Side by side, the edges between the same
// two nodes are spread across the way from one to the other, a few pixels
// apart, the same way whichever end each starts from.
void GraphCanvas::edgeLines(Frame &frame) const {
    const QList<GraphDrawing::Edge> &links = m_drawing->edges();
    frame.lines.clear();
    frame.lines.reserve(links.size());
    for (const GraphDrawing::Edge &edge : links)
        frame.lines << QLineF(frame.at.at(edge.from), frame.at.at(edge.to));
    if (!m_sideBySide)
        return;
    std::map<std::pair<int, int>, QList<int>> between;
    for (int index = 0; index < links.size(); ++index)
        between[std::minmax(links.at(index).from, links.at(index).to)] << index;
    for (const auto &[pair, indexes] : between) {
        if (indexes.size() < 2)
            continue;
        const QPointF way = frame.at.at(pair.second) - frame.at.at(pair.first);
        const double length = std::hypot(way.x(), way.y());
        if (length < 1e-6)
            continue;
        const QPointF across(-way.y() / length, way.x() / length);
        for (qsizetype k = 0; k < indexes.size(); ++k) {
            const double gap = std::max(6.0, links.at(indexes.at(k)).width * 2.5);
            frame.lines[indexes.at(k)].translate(across * ((double(k) - double(indexes.size() - 1) / 2) * gap));
        }
    }
}

void GraphCanvas::paintGuides(QPainter *painter, const Frame &frame) const {
    painter->setBrush(Qt::NoBrush);
    for (const GraphDrawing::Guide &guide : m_drawing->guides()) {
        const QColor ink = guide.color.isEmpty() ? m_foreground : colorOf(guide.color);
        painter->setPen(QPen(faint(ink, 0.35), 1));
        const double radius = guide.radius * m_zoom;
        painter->drawEllipse(toScreen(guide.centre), radius, radius);
    }
    Q_UNUSED(frame);
}

namespace {

// What sets one edge's pen apart from another's, in the order they are
// drawn: the quiet under the lit, the ink's under the accent's.
using EdgeStyle = std::tuple<bool, bool, QRgb, double, GraphDrawing::Line>;

[[nodiscard]] QPen penOf(const EdgeStyle &style) {
    const auto &[bright, bridge, color, width, line] = style;
    QPen pen(QColor::fromRgba(color), width);
    switch (line) {
    case GraphDrawing::Line::Dashed:
        pen.setDashPattern({4, 4});
        break;
    case GraphDrawing::Line::DashDotted:
        pen.setDashPattern({6, 3, 1, 3});
        break;
    case GraphDrawing::Line::Dotted:
        // Round dots, as wide as the line: a square cap would draw short dashes.
        pen.setCapStyle(Qt::RoundCap);
        pen.setDashPattern({0.01, 2.5});
        break;
    default:
        break;
    }
    return pen;
}

} // namespace

// The edges, under everything: those of the selected node stand out and the
// others step back; with nothing selected all are quiet. An edge across two
// parts, or out to an outer node, belongs to neither: it is drawn dashed, in
// the accent, wherever it shows. An owner may give an edge its own color,
// width and line, and step it back.
void GraphCanvas::paintEdges(QPainter *painter, const Frame &frame) const {
    const QList<GraphDrawing::Edge> &links = m_drawing->edges();
    const QList<GraphDrawing::Node> &shown = m_drawing->nodes();
    const int selected = frame.selected;
    std::map<EdgeStyle, QList<QLineF>> batches;
    QList<int> arrows;
    const QRectF &view = frame.view;
    for (int index = 0; index < links.size(); ++index) {
        const GraphDrawing::Edge &edge = links.at(index);
        const QPointF a = frame.lines.at(index).p1(), b = frame.lines.at(index).p2();
        if ((a.x() < view.left() && b.x() < view.left()) || (a.x() > view.right() && b.x() > view.right())
            || (a.y() < view.top() && b.y() < view.top()) || (a.y() > view.bottom() && b.y() > view.bottom()))
            continue;
        const bool bright = selected >= 0 && (edge.from == selected || edge.to == selected) && !edge.faint;
        const bool bridge = edge.across || shown.at(edge.from).outer || shown.at(edge.to).outer;
        const QColor base = !edge.color.isEmpty() ? colorOf(edge.color) : bridge ? m_accent : m_foreground;
        const bool quiet = selected < 0 || !m_stepBack;
        double alpha = bright ? (bridge ? 1.0 : 0.78) : bridge ? (quiet ? 0.6 : 0.22) : (quiet ? 0.24 : 0.09);
        if (edge.faint)
            alpha *= 0.4;
        const double usual = bright ? 1.6 : bridge ? 1.2 : 1;
        const double width = edge.width > 0 ? edge.width * (bright ? 1.33 : 1) : usual;
        const GraphDrawing::Line line = edge.line != GraphDrawing::Line::Default ? edge.line
                                        : bridge                                 ? GraphDrawing::Line::Dashed
                                                                                 : GraphDrawing::Line::Solid;
        batches[{bright, bridge, faint(base, alpha).rgba(), width, line}] << frame.lines.at(index);
        if (bright)
            arrows << index;
    }
    for (const auto &[style, lines] : batches) {
        painter->setPen(penOf(style));
        painter->drawLines(lines);
    }
    // Which way a relation runs, for those of the selected node.
    painter->setPen(Qt::NoPen);
    for (const int index : std::as_const(arrows)) {
        const GraphDrawing::Edge &edge = links.at(index);
        const QPointF a = frame.lines.at(index).p1(), b = frame.lines.at(index).p2();
        const double length = std::hypot(b.x() - a.x(), b.y() - a.y());
        if (length < frame.radius.at(edge.to) + 14)
            continue;
        painter->setBrush(edge.color.isEmpty() ? faint(m_foreground, 0.78) : colorOf(edge.color));
        const QPointF along = (b - a) / length, across(-along.y(), along.x());
        const QPointF tip = b - along * (frame.radius.at(edge.to) + 3);
        painter->drawPolygon(QPolygonF{tip, tip - along * 8 + across * 4, tip - along * 8 - across * 4});
    }
}

// The nodes: the dimmed ones first, so what matters lies on top. With
// hundreds in view their small drawings are only noise (and the slow part
// of a frame), so then just those around the selection keep them.
void GraphCanvas::paintNodes(QPainter *painter, const Frame &frame) const {
    const QList<GraphDrawing::Node> &shown = m_drawing->nodes();
    const int count = int(shown.size());
    const int selected = frame.selected;
    const QColor dark = luminance(m_background) < luminance(m_foreground) ? m_background : m_foreground;
    const QColor light = luminance(m_background) < luminance(m_foreground) ? m_foreground : m_background;
    const bool crowded = std::ranges::count(frame.inView, true) > 220;
    const QPainterPath none;
    for (const bool pass : {false, true})
        for (int row = 0; row < count; ++row) {
            const GraphDrawing::Node &node = shown.at(row);
            if (!frame.inView.at(row) || (frame.lit.at(row) && !node.faint) != pass)
                continue;
            const QColor own = node.outer ? mixed(colorOf(node.color), m_background, 0.45) : colorOf(node.color);
            const QColor fill = pass ? own : mixed(own, m_background, 0.72);
            // Crowded, only those around the selection are told by what is inside them.
            const bool told = !crowded || (selected >= 0 && pass);
            const QPainterPath &glyph = told ? m_drawing->glyph(node.kind) : none;
            const QString mark = told ? node.mark : QString();
            if (node.outlined)
                GraphPaint::outline(painter, frame.at.at(row), frame.radius.at(row), glyph, fill, m_background, mark);
            else
                GraphPaint::disc(painter, frame.at.at(row), frame.radius.at(row), glyph, fill,
                                 pass ? GraphPaint::inkOn(fill, dark, light) : mixed(GraphPaint::inkOn(own, dark, light), fill, 0.6), mark);
        }
    painter->setBrush(Qt::NoBrush);
    const auto ring = [&](int row, const QPen &pen, double out) {
        painter->setPen(pen);
        painter->drawEllipse(frame.at.at(row), frame.radius.at(row) + out, frame.radius.at(row) + out);
    };
    if (frame.centre >= 0 && frame.centre != selected)
        ring(frame.centre, QPen(faint(m_foreground, 0.5), 1.5), 4);
    if (frame.hovered >= 0 && frame.hovered != selected)
        ring(frame.hovered, QPen(faint(m_foreground, 0.7), 1.5), 3);
    if (selected >= 0)
        ring(selected, QPen(m_accent, 2.5), 4);
}

// What is written where the owner put it, before any name: each node's disc,
// each guide's label at its top, and the rim's labels at the view's edges.
// The names then go where none of these is.
void GraphCanvas::takeFixedText(QPainter *painter, Frame &frame) {
    const QList<GraphDrawing::Node> &shown = m_drawing->nodes();
    for (int row = 0; row < shown.size(); ++row)
        if (frame.inView.at(row))
            frame.taken.take(QRectF(frame.at.at(row).x() - frame.radius.at(row), frame.at.at(row).y() - frame.radius.at(row),
                                    frame.radius.at(row) * 2, frame.radius.at(row) * 2));
    frame.nodes = frame.taken.count();
    if (frame.selected >= 0) {
        const QPointF at = frame.at.at(frame.selected);
        const double out = frame.radius.at(frame.selected) + 4;
        frame.names.take(QRectF(at.x() - out, at.y() - out, out * 2, out * 2));
    }
    const auto plate = [&](const QRectF &box, double opacity) {
        frame.taken.take(box);
        frame.names.take(box);
        painter->setPen(Qt::NoPen);
        painter->setBrush(faint(m_background, opacity));
        painter->drawRoundedRect(box, 3, 3);
    };

    const QFontMetricsF small(fontOf(11));
    painter->setFont(fontOf(11));
    // Where the nodes' names would go, under each: a guide's label keeps off
    // them too when it can, so that it does not cost a node its name.
    const bool labelled = std::ranges::any_of(m_drawing->guides(), [](const GraphDrawing::Guide &guide) { return !guide.label.isEmpty(); });
    Taken named(width(), height());
    if (labelled)
        for (int row = 0; row < shown.size(); ++row)
            if (frame.inView.at(row)) {
                const double wide = std::max(m_names.at(row).width, m_captions.at(row).width);
                named.take(QRectF(frame.at.at(row).x() - wide / 2 - 5, frame.at.at(row).y() + frame.radius.at(row) + 4, wide + 10,
                                  m_captions.at(row).text.isEmpty() ? 18 : 31));
            }
    for (const GraphDrawing::Guide &guide : m_drawing->guides()) {
        if (guide.label.isEmpty())
            continue;
        // On the circle at its top, or as near the top as is clear of the
        // nodes and of the labels before it (and of the nodes' names, if that
        // can be had); left out when none of that is.
        const double wide = small.horizontalAdvance(guide.label);
        const double radius = guide.radius * m_zoom;
        const QPointF middle = toScreen(guide.centre);
        std::optional<QRectF> found;
        for (const bool spareNames : {true, false})
            for (int step = 0; step <= 8 && !found; ++step)
                for (const int sign : {1, -1}) {
                    const double angle = sign * step * 10 * std::numbers::pi / 180;
                    const QPointF on = middle + QPointF(std::sin(angle), -std::cos(angle)) * radius;
                    const QRectF box(on.x() - wide / 2 - 4, on.y() - 8, wide + 8, 16);
                    if (frame.view.contains(box) && frame.taken.free(box) && (!spareNames || named.free(box))) {
                        found = box;
                        break;
                    }
                    if (step == 0)
                        break;
                }
        if (!found)
            continue;
        plate(*found, 0.9);
        m_labelsWritten << *found;
        painter->setPen(faint(guide.color.isEmpty() ? m_foreground : colorOf(guide.color), 0.7));
        painter->drawText(*found, Qt::AlignCenter, guide.label);
    }

    const QFontMetricsF names(fontOf(12)), captions(fontOf(10));
    constexpr double margin = 6;
    const auto sizeOf = [&names, &captions](const GraphDrawing::RimLabel &label) {
        const QString name = shortened(label.name, 26), caption = shortened(label.caption, 30);
        return QSizeF(std::max(names.horizontalAdvance(name), captions.horizontalAdvance(caption)) + 10, caption.isEmpty() ? 18 : 31);
    };
    const auto write = [&](const GraphDrawing::RimLabel &label, const QRectF &box) {
        plate(box, 0.85);
        m_labelsWritten << box;
        const double ink = label.faint ? 0.4 : 0.85;
        painter->setFont(fontOf(12));
        painter->setPen(faint(m_foreground, ink));
        painter->drawText(QRectF(box.left(), box.top(), box.width(), 18), Qt::AlignCenter, shortened(label.name, 26));
        if (!label.caption.isEmpty()) {
            painter->setFont(fontOf(10));
            painter->setPen(faint(m_foreground, label.faint ? 0.25 : 0.55));
            painter->drawText(QRectF(box.left(), box.top() + 16, box.width(), 13), Qt::AlignCenter, shortened(label.caption, 30));
        }
    };
    const QList<GraphDrawing::RimLabel> &rim = m_drawing->rimLabels();
    for (const Qt::Edge side : {Qt::TopEdge, Qt::BottomEdge, Qt::LeftEdge, Qt::RightEdge}) {
        const auto onSide = rim
                            | std::views::filter([side](const GraphDrawing::RimLabel &label) { return !label.angle && label.side == side; })
                            | std::ranges::to<QList<GraphDrawing::RimLabel>>();
        for (qsizetype k = 0; k < onSide.size(); ++k) {
            const GraphDrawing::RimLabel &label = onSide.at(k);
            const QSizeF size = sizeOf(label);
            const double wide = size.width(), tall = size.height();
            // Spread along the side, a little in from it.
            const double share = (double(k) + 0.5) / double(onSide.size());
            QPointF corner;
            switch (side) {
            case Qt::TopEdge:
                corner = QPointF(width() * share - wide / 2, margin);
                break;
            case Qt::BottomEdge:
                corner = QPointF(width() * share - wide / 2, height() - margin - tall);
                break;
            case Qt::LeftEdge:
                corner = QPointF(margin, height() * share - tall / 2);
                break;
            case Qt::RightEdge:
                corner = QPointF(width() - margin - wide, height() * share - tall / 2);
                break;
            }
            write(label, QRectF(corner, size));
        }
    }
    // By an angle: from the middle of the view that way, as far as the
    // label fits inside the margin.
    for (const GraphDrawing::RimLabel &label : rim) {
        if (!label.angle)
            continue;
        const QSizeF size = sizeOf(label);
        const double turn = *label.angle * std::numbers::pi / 180;
        const QPointF way(std::sin(turn), -std::cos(turn));
        const double outX = std::max(0.0, width() / 2 - margin - size.width() / 2);
        const double outY = std::max(0.0, height() / 2 - margin - size.height() / 2);
        const double far = std::min(std::abs(way.x()) > 1e-9 ? outX / std::abs(way.x()) : outY / std::abs(way.y()),
                                    std::abs(way.y()) > 1e-9 ? outY / std::abs(way.y()) : outX / std::abs(way.x()));
        const QPointF middle = QPointF(width() / 2, height() / 2) + way * far;
        write(label, QRectF(middle - QPointF(size.width() / 2, size.height() / 2), size));
    }
}

// The names: the selected node's and its neighbours' first, then the best
// connected, each only where no name stands already. That alone makes a far
// view name its hubs and a near view name everything.
void GraphCanvas::paintNames(QPainter *painter, Frame &frame) {
    const QList<GraphDrawing::Node> &shown = m_drawing->nodes();
    const int selected = frame.selected, hovered = frame.hovered;
    const QList<bool> &lit = frame.lit, &near = frame.near;
    auto order = std::views::iota(0, int(shown.size())) | std::views::filter([&frame](int row) { return frame.inView.at(row); })
                 | std::ranges::to<QList<int>>();
    const auto weight = [&](int row) {
        return (row == selected ? 4000000 : 0) + (row == hovered ? 2000000 : 0) + (near.at(row) ? 1000000 : 0) + shown.at(row).degree;
    };
    std::ranges::stable_sort(order, std::ranges::greater{}, weight);
    painter->setFont(fontOf(12));
    const QColor plate = faint(m_background, 0.8);
    for (const int row : std::as_const(order)) {
        if (frame.taken.count() - frame.nodes >= 260)
            break;
        // The selected node's neighbours are what a selection is for, so
        // they are named whatever is in the way, unless there are crowds of them.
        const bool must = row == selected || row == hovered || (near.at(row) && m_drawing->beside(selected).size() <= 14);
        // A speck has no room for a name, unless it is the one asked about.
        if (!must && frame.radius.at(row) < 4.5 && !near.at(row))
            continue;
        const bool captioned = !m_captions.at(row).text.isEmpty();
        const double wide = std::max(m_names.at(row).width, m_captions.at(row).width);
        const QPointF at = frame.at.at(row);
        const QRectF box(at.x() - wide / 2 - 5, at.y() + frame.radius.at(row) + (row == selected || row == hovered ? 7 : 4), wide + 10,
                         captioned ? 31 : 18);
        // Not even the selected node's name goes over a word the owner put
        // down; every other one also keeps off the nodes.
        if (!frame.names.free(box) || (!must && !frame.taken.free(box)))
            continue;
        frame.taken.take(box);
        frame.names.take(box);
        m_namesWritten.insert(shown.at(row).id, box);
        painter->setPen(Qt::NoPen);
        painter->setBrush(plate);
        painter->drawRoundedRect(box, 3, 3);
        const bool bright = lit.at(row) && !shown.at(row).faint;
        const double ink = (bright ? 1.0 : 0.38) * (shown.at(row).outer && row != selected ? 0.8 : 1.0);
        painter->setPen(faint(m_foreground, ink));
        painter->drawText(QRectF(box.left(), box.top(), box.width(), 18), Qt::AlignCenter, m_names.at(row).text);
        if (captioned) {
            painter->setFont(fontOf(10));
            painter->setPen(faint(m_foreground, ink * 0.6));
            painter->drawText(QRectF(box.left(), box.top() + 16, box.width(), 13), Qt::AlignCenter, m_captions.at(row).text);
            painter->setFont(fontOf(12));
        }
    }
}

// What the edges say: those of the selected node always, the others once
// the view is near enough for them to be read.
void GraphCanvas::paintRelations(QPainter *painter, Frame &frame) const {
    const QList<GraphDrawing::Edge> &links = m_drawing->edges();
    const int selected = frame.selected;
    painter->setFont(fontOf(11));
    const bool near = m_zoom >= 1.35;
    for (int index = 0; index < links.size() && frame.taken.count() - frame.nodes < 420; ++index) {
        const bool ofSelected = selected >= 0 && (links.at(index).from == selected || links.at(index).to == selected);
        if (!ofSelected && (!near || selected >= 0))
            continue;
        const QPointF middle = frame.lines.at(index).center();
        if (!frame.view.contains(middle))
            continue;
        const QRectF box(middle.x() - m_relations.at(index).width / 2 - 4, middle.y() - 8, m_relations.at(index).width + 8, 16);
        if (!frame.taken.free(box))
            continue;
        frame.taken.take(box);
        painter->setPen(Qt::NoPen);
        painter->setBrush(faint(m_background, 0.9));
        painter->drawRoundedRect(box, 3, 3);
        painter->setPen(faint(m_foreground, ofSelected ? 0.85 : 0.6));
        painter->drawText(box, Qt::AlignCenter, m_relations.at(index).text);
    }
}

} // namespace shelfkit
