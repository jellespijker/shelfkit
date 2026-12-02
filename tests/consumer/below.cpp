#include "shelfkit/core/graphlayout.h"

#include <QCoreApplication>

// An app's code below its window: Qt Core and the kit's core, nothing drawn.
int main(int argc, char **argv) {
    const QCoreApplication app(argc, argv);
    shelfkit::GraphLayout layout;
    layout.start(3, {{0, 1}, {1, 2}});
    layout.settle();
    return layout.settled() && layout.positions().size() == 3 ? 0 : 1;
}
