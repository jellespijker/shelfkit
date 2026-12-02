#include "shelfkit/core/kit.h"

#include <QCoreApplication>

// An app's code below its window: Qt Core and the kit's core, nothing drawn.
int main(int argc, char **argv)
{
    const QCoreApplication app(argc, argv);
    return shelfkit::kitName().isEmpty() ? 1 : 0;
}
