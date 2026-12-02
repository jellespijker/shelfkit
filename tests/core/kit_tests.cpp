#include "shelfkit/core/kit.h"
#include "suite.h"

#include <QCoreApplication>
#include <QTest>

class KitTests : public QObject
{
    Q_OBJECT

private slots:
    void theKitHasAName() { QCOMPARE(shelfkit::kitName(), QStringLiteral("shelfkit")); }

    // What shelfkit_core holds runs with no window: no QGuiApplication exists here.
    void runsWithNoWindow()
    {
        QVERIFY(QCoreApplication::instance() != nullptr);
        QVERIFY(!QCoreApplication::instance()->inherits("QGuiApplication"));
    }
};

SHELFKIT_TEST(KitTests)
#include "kit_tests.moc"
