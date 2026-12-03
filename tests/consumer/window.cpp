#include "shelfkit/quick/graphcanvas.h"

#include <QGuiApplication>

// An app's window code: the one place that links shelfkit_quick.
int main(int argc, char **argv) {
    const QGuiApplication app(argc, argv);
    shelfkit::GraphCanvas canvas;
    return canvas.drawing() == nullptr ? 0 : 1;
}
