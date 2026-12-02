#include "suite.h"

#include <QTest>

// shelfkit_core's tests run with no window system at all; shelfkit_quick's with
// the offscreen one (tests/tests.cmake).
#ifdef SHELFKIT_TEST_WINDOWED
#include <QGuiApplication>
using Application = QGuiApplication;
#else
#include <QCoreApplication>
using Application = QCoreApplication;
#endif

namespace shelfkit::tests {

std::vector<Suite> &suites() {
    static std::vector<Suite> all;
    return all;
}

} // namespace shelfkit::tests

int main(int argc, char **argv) {
    const Application app(argc, argv);
    const auto &suites = shelfkit::tests::suites();
    if (suites.empty()) {
        qCritical("No test is registered: a binary that tests nothing must not pass.");
        return 1;
    }
    int failed = 0;
    for (const auto &make : suites) {
        const auto suite = make();
        failed += QTest::qExec(suite.get(), argc, argv);
    }
    return failed == 0 ? 0 : 1;
}
