#pragma once

#include <QQuickItem>

// Stands in until the kit's first drawn part lands (the graph's canvas, #2), so
// shelfkit_quick has a source to compile and its tests an item to put in a
// window. Remove it then.
namespace shelfkit {

// An item that draws nothing and carries the kit's name.
class KitItem : public QQuickItem
{
    Q_OBJECT
    Q_PROPERTY(QString kitName READ kitName CONSTANT)

public:
    using QQuickItem::QQuickItem;

    [[nodiscard]] QString kitName() const;
};

} // namespace shelfkit
