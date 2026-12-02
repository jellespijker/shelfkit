#include "shelfkit/quick/kititem.h"
#include "suite.h"

#include <QGuiApplication>
#include <QQuickWindow>
#include <QTest>

class KitItemTests : public QObject
{
    Q_OBJECT

private slots:
    // A test that opened a window on the developer's desktop would not run in CI.
    void runsOffscreen() { QCOMPARE(QGuiApplication::platformName(), QStringLiteral("offscreen")); }

    void anItemOfTheKitSitsInAWindow()
    {
        QQuickWindow window;
        shelfkit::KitItem item(window.contentItem());
        window.show();
        QVERIFY(QTest::qWaitForWindowExposed(&window));
        QCOMPARE(item.window(), &window);
        QCOMPARE(item.property("kitName").toString(), QStringLiteral("shelfkit"));
    }
};

SHELFKIT_TEST(KitItemTests)
#include "kititem_tests.moc"
