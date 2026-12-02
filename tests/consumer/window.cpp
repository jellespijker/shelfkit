#include "shelfkit/quick/kititem.h"

#include <QGuiApplication>

// An app's window code: the one place that links shelfkit_quick.
int main(int argc, char **argv)
{
    const QGuiApplication app(argc, argv);
    const shelfkit::KitItem item;
    return item.kitName().isEmpty() ? 1 : 0;
}
