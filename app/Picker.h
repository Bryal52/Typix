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

    // Shows the list and waits; returns the index of the chosen item or -1.
    static int pick(const QString& placeholder, const QList<Item>& items);
    // The list as it would look, for checking the design without a screen (--snapshot-picker).
    static QImage snapshot(const QString& placeholder, const QList<Item>& items, const QString& filter = {});

protected:
    bool eventFilter(QObject* watched, QEvent* event) override;
    void changeEvent(QEvent* event) override;

private:
    Picker(const QString& placeholder, const QList<Item>& items);
    void filter(const QString& text);
    void finish(int index);

    QList<Item> items_;
    QLineEdit* edit_ = nullptr;
    QListWidget* list_ = nullptr;
    QEventLoop* loop_ = nullptr;
    int result_ = -1;
    bool done_ = false;
    bool armed_ = false;  // closes on losing focus only after it has had it
};

}  // namespace typix
