// The list window, run on Qt's offscreen platform: nothing appears on the screen and no real key
// is pressed; the keys come the way the keyboard listener hands them over.
#include "Picker.h"

#include <QApplication>
#include <QTest>
#include <QTimer>

using namespace typix;

namespace {

const QList<Picker::Item> kItems = {
    {QStringLiteral("Было перепроверено на iPhone"), QStringLiteral(":tst"), QString()},
    {QStringLiteral("Было перепроверено на Galaxy"), QStringLiteral(":tst"), QString()},
    {QStringLiteral("Версия приложения"), QStringLiteral(":ver"), QStringLiteral("build number")},
};

// Picker::pick waits in its own event loop; the keys are scheduled before it starts. The timers
// belong to `scope`, so none of them is left to fire into the next test's list (on a slow machine
// the safety Escape of one test used to land in the next one).
int pickWith(const QList<std::pair<int, QString>>& keys, const QList<Picker::Item>& items = kItems)
{
    QObject scope;
    int delay = 20;
    for (const auto& [key, text] : keys) {
        QTimer::singleShot(delay, &scope, [key, text] { Picker::key(key, text); });
        delay += 10;
    }
    QTimer::singleShot(delay + 2000, &scope, [] { Picker::key(Qt::Key_Escape, {}); });  // never hang
    return Picker::pick(QStringLiteral("test"), items);
}

}  // namespace

class TestUi : public QObject {
    Q_OBJECT

private slots:
    void enterTakesTheFirst() { QCOMPARE(pickWith({{Qt::Key_Return, {}}}), 0); }

    void downThenEnter() { QCOMPARE(pickWith({{Qt::Key_Down, {}}, {Qt::Key_Return, {}}}), 1); }

    void downStopsAtTheEnd()
    {
        QCOMPARE(pickWith({{Qt::Key_Down, {}}, {Qt::Key_Down, {}}, {Qt::Key_Down, {}}, {Qt::Key_Down, {}},
                           {Qt::Key_Return, {}}}),
                 2);
    }

    void upStopsAtTheTop() { QCOMPARE(pickWith({{Qt::Key_Up, {}}, {Qt::Key_Return, {}}}), 0); }

    void pageKeys()
    {
        QCOMPARE(pickWith({{Qt::Key_PageDown, {}}, {Qt::Key_Return, {}}}), 2);
        QCOMPARE(pickWith({{Qt::Key_PageDown, {}}, {Qt::Key_PageUp, {}}, {Qt::Key_Return, {}}}), 0);
    }

    void escapeCancels() { QCOMPARE(pickWith({{Qt::Key_Escape, {}}}), -1); }

    void typingFilters()
    {
        // "gal" leaves only the Galaxy line; its index in the full list comes back.
        QCOMPARE(pickWith({{0, QStringLiteral("g")}, {0, QStringLiteral("a")}, {0, QStringLiteral("l")},
                           {Qt::Key_Return, {}}}),
                 1);
    }

    void filterLooksAtTriggersAndSearchText()
    {
        QCOMPARE(pickWith({{0, QStringLiteral(":")}, {0, QStringLiteral("v")}, {Qt::Key_Return, {}}}), 2);
        QCOMPARE(pickWith({{0, QStringLiteral("b")}, {0, QStringLiteral("u")}, {0, QStringLiteral("i")},
                           {0, QStringLiteral("l")}, {Qt::Key_Return, {}}}),
                 2);
    }

    void severalWordsMustAllFit()
    {
        QCOMPARE(pickWith({{0, QStringLiteral("было")}, {0, QStringLiteral(" ")}, {0, QStringLiteral("iph")},
                           {Qt::Key_Return, {}}}),
                 0);
    }

    void backspaceWidensTheFilterAgain()
    {
        QCOMPARE(pickWith({{0, QStringLiteral("gx")}, {Qt::Key_Backspace, {}}, {Qt::Key_Down, {}},
                           {Qt::Key_Return, {}}}),
                 1);  // "g" fits only the Galaxy line
    }

    void nothingFoundCannotBeChosen()
    {
        QCOMPARE(pickWith({{0, QStringLiteral("zzzz")}, {Qt::Key_Return, {}}, {Qt::Key_Escape, {}}}), -1);
    }

    void controlCharactersAreIgnored()
    {
        QCOMPARE(pickWith({{0, QStringLiteral("\t")}, {0, QStringLiteral("\x01")}, {Qt::Key_Return, {}}}), 0);
    }

    void clickOutsideCancels()
    {
        QObject scope;
        QTimer::singleShot(30, &scope, [] {
            QCursor::setPos(-5000, -5000);
            Picker::click();
        });
        QTimer::singleShot(3000, &scope, [] { Picker::key(Qt::Key_Escape, {}); });
        QCOMPARE(Picker::pick(QStringLiteral("test"), kItems), -1);
    }

    void keysWithoutAListAreHarmless()
    {
        Picker::key(Qt::Key_Return, {});
        Picker::key(0, QStringLiteral("x"));
        Picker::click();
    }

    void emptyList() { QCOMPARE(pickWith({{Qt::Key_Return, {}}, {Qt::Key_Escape, {}}}, {}), -1); }

    void manyItems()
    {
        QList<Picker::Item> items;
        for (int i = 0; i < 2000; ++i)
            items.append({QStringLiteral("Шаблон %1").arg(i), QStringLiteral(":t%1").arg(i), QString()});
        QCOMPARE(pickWith({{0, QStringLiteral("1999")}, {Qt::Key_Return, {}}}, items), 1999);
    }

#ifdef Q_OS_MACOS
    // From the log of 2026-12-23: the list was closed because what was behind it turned dark.
    // The window is the panel and nothing more; no half-transparent black around it.
    void nothingDarkAroundTheList()
    {
        const QImage image = Picker::snapshot(QStringLiteral("test"), kItems).convertToFormat(QImage::Format_ARGB32);
        QCOMPARE(qAlpha(image.pixel(0, 0)), 0);
        QVERIFY(qAlpha(image.pixel(image.width() / 2, 4)) == 255);
        QVERIFY(qAlpha(image.pixel(4, image.height() / 2)) == 255);
    }
#endif

    void snapshotDraws()
    {
        const QImage image = Picker::snapshot(QStringLiteral("test"), kItems, QStringLiteral("gal"));
        QVERIFY(!image.isNull());
        QVERIFY(image.width() > 300);
    }
};

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");  // never on the real screen
    QApplication app(argc, argv);
    TestUi test;
    return QTest::qExec(&test, argc, argv);
}

#include "tst_ui.moc"
