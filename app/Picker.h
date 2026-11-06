#pragma once
// The small floating list: several snippets for one trigger, a choice variable, the search.

#include <QWidget>

class QLineEdit;
class QListWidget;
class QEventLoop;

namespace typix {

class Picker : public QWidget {
    Q_OBJECT
public:
    struct Item {
        QString title;
        QString detail;  // trigger, shown on the right
        QString search;  // extra text the filter looks at
    };

    // Shows the list and waits; returns the index of the chosen item or -1. The list never takes
    // the keyboard from the application being typed into: while it is open the keyboard listener
    // catches the keys and hands them over through key().
    static int pick(const QString& placeholder, const QList<Item>& items);
    static void key(int key, const QString& text);
    // A mouse click somewhere: outside the list it closes the list.
    static void click();
    // The list as it would look, for checking the design without a screen (--snapshot-picker).
    static QImage snapshot(const QString& placeholder, const QList<Item>& items, const QString& filter = {});

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;

private:
    Picker(const QString& placeholder, const QList<Item>& items);
    void filter(const QString& text);
    void finish(int index);
    bool handleKey(int key);  // navigation keys; false for the rest

    QList<Item> items_;
    QStringList haystacks_;  // what the filter looks at, per item, case-folded once
    QLineEdit* edit_ = nullptr;
    QListWidget* list_ = nullptr;
    QEventLoop* loop_ = nullptr;
    int result_ = -1;
    bool done_ = false;
    static Picker* current_;
};

}  // namespace typix
