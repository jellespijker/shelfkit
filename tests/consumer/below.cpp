#include "shelfkit/core/aichoice.h"
#include "shelfkit/core/aiestimate.h"
#include "shelfkit/core/graphlayout.h"

#include <QCoreApplication>

// An app's code below its window: Qt Core and the kit's core, nothing drawn.
int main(int argc, char **argv) {
    const QCoreApplication app(argc, argv);
    shelfkit::GraphLayout layout;
    layout.start(3, {{0, 1}, {1, 2}});
    layout.settle();

    shelfkit::AiSettings settings;
    settings.provider = QStringLiteral("off");
    shelfkit::Failure why;
    const bool off = !shelfkit::Ai::provider(settings, &why) && why.code() == shelfkit::Failure::Code::AiOff;
    shelfkit::AiEstimate estimate;
    estimate.add({.system = {}, .prompt = QStringLiteral("words"), .tier = shelfkit::AiRequest::Quick, .model = {}});

    return layout.settled() && layout.positions().size() == 3 && off && estimate.tokens() == 2 ? 0 : 1;
}
