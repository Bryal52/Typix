#include "Picker.h"

#include "Lang.h"

#include <QApplication>
#include <QCursor>
#include <QEventLoop>
#include <QGraphicsDropShadowEffect>
#include <QKeyEvent>
#include <QLineEdit>
#include <QListWidget>
#include <QPainter>
#include <QScreen>
#include <QStyledItemDelegate>
#include <QVBoxLayout>

namespace typix {

namespace {

const QColor kAccent(0x14, 0xb8, 0xa6);  // Typix teal
const int kRowHeight = 40;
const int kVisibleRows = 8;
const int kWidth = 580;

bool darkTheme()
{
    return QApplication::palette().color(QPalette::Window).lightness() < 128;
}

// Title on the left, trigger on the right in a quiet colour.
class RowDelegate : public QStyledItemDelegate {
public:
    using QStyledItemDelegate::QStyledItemDelegate;

    QSize sizeHint(const QStyleOptionViewItem&, const QModelIndex&) const override { return {kWidth, kRowHeight}; }

    void paint(QPainter* p, const QStyleOptionViewItem& option, const QModelIndex& index) const override
    {
        p->save();
        p->setRenderHint(QPainter::Antialiasing);
        const bool dark = darkTheme();
        const QRect r = option.rect.adjusted(6, 2, -6, -2);
        if (option.state & QStyle::State_Selected) {
            QColor bg = kAccent;
            bg.setAlpha(dark ? 120 : 70);
            p->setBrush(bg);
            p->setPen(Qt::NoPen);
            p->drawRoundedRect(r, 8, 8);
        }
        const QColor text = dark ? QColor(0xf2, 0xf4, 0xf5) : QColor(0x16, 0x1b, 0x1f);
        const QColor quiet = dark ? QColor(0x9a, 0xa4, 0xab) : QColor(0x6b, 0x76, 0x7e);
        const QString detail = index.data(Qt::UserRole).toString();
        QFont detailFont = option.font;
        detailFont.setPixelSize(13);
        p->setFont(detailFont);
        const QFontMetrics dm(p->font());
        const int detailWidth = detail.isEmpty() ? 0 : qMin(dm.horizontalAdvance(detail) + 2, r.width() / 3);
        if (!detail.isEmpty()) {
            p->setPen(quiet);
            p->drawText(r.adjusted(0, 0, -12, 0), Qt::AlignVCenter | Qt::AlignRight,
                        dm.elidedText(detail, Qt::ElideRight, detailWidth));
        }
        QFont titleFont = option.font;
        titleFont.setPixelSize(15);
        p->setFont(titleFont);
        const QRect titleRect = r.adjusted(12, 0, -(detailWidth + 24), 0);
        p->setPen(text);
        p->drawText(titleRect, Qt::AlignVCenter | Qt::AlignLeft,
                    QFontMetrics(p->font()).elidedText(index.data(Qt::DisplayRole).toString(), Qt::ElideRight,
                                                       titleRect.width()));
        p->restore();
    }
};

}  // namespace

Picker::Picker(const QString& placeholder, const QList<Item>& items) : items_(items)
{
    // On top of everything, but the application being typed into keeps the focus.
    setWindowFlags(Qt::Tool | Qt::FramelessWindowHint | Qt::WindowStaysOnTopHint | Qt::WindowDoesNotAcceptFocus);
    setAttribute(Qt::WA_TranslucentBackground);
    setAttribute(Qt::WA_ShowWithoutActivating);
    setAttribute(Qt::WA_MacAlwaysShowToolWindow);

    const bool dark = darkTheme();
    auto* panel = new QWidget(this);
    panel->setObjectName(QStringLiteral("panel"));
    panel->setStyleSheet(QStringLiteral(
        "#panel { background: %1; border: 1px solid %2; border-radius: 14px; }"
        "QLineEdit { background: transparent; border: none; border-bottom: 1px solid %2;"
        "  padding: 12px 16px; font-size: 17px; color: %3; selection-background-color: %4; }"
        "QListWidget { background: transparent; border: none; outline: none; padding: 6px 0; }")
        .arg(dark ? QStringLiteral("#22282c") : QStringLiteral("#fbfcfc"),
             dark ? QStringLiteral("#3a4248") : QStringLiteral("#dfe4e7"),
             dark ? QStringLiteral("#f2f4f5") : QStringLiteral("#161b1f"), kAccent.name()));
    panel->setFixedWidth(kWidth);
#ifndef Q_OS_MACOS
    // macOS gives the window its own light shadow; a second one only darkened what is behind.
    auto* shadow = new QGraphicsDropShadowEffect(panel);
    shadow->setBlurRadius(36);
    shadow->setOffset(0, 10);
    shadow->setColor(QColor(0, 0, 0, dark ? 150 : 70));
    panel->setGraphicsEffect(shadow);
    const QMargins shadowRoom(24, 16, 24, 32);
#else
    const QMargins shadowRoom;
#endif

    edit_ = new QLineEdit(panel);
    edit_->setPlaceholderText(placeholder);
    edit_->installEventFilter(this);
    list_ = new QListWidget(panel);
    list_->setItemDelegate(new RowDelegate(list_));
    list_->setVerticalScrollBarPolicy(Qt::ScrollBarAsNeeded);
    list_->setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
    list_->setFocusPolicy(Qt::NoFocus);

    auto* inner = new QVBoxLayout(panel);
    inner->setContentsMargins(0, 0, 0, 0);
    inner->setSpacing(0);
    inner->addWidget(edit_);
    inner->addWidget(list_);
    auto* outer = new QVBoxLayout(this);
    outer->setContentsMargins(shadowRoom);
    outer->addWidget(panel);

    for (const Item& item : items_)
        haystacks_.append((item.title + QLatin1Char(' ') + item.detail + QLatin1Char(' ') + item.search).toCaseFolded());
    connect(edit_, &QLineEdit::textChanged, this, &Picker::filter);
    connect(list_, &QListWidget::itemClicked, this, [this](QListWidgetItem* item) {
        finish(item->data(Qt::UserRole + 1).toInt());
    });
    filter(QString());
}

void Picker::filter(const QString& text)
{
    list_->clear();
    const QStringList words = text.toCaseFolded().split(QLatin1Char(' '), Qt::SkipEmptyParts);
    for (int i = 0; i < items_.size(); ++i) {
        const Item& item = items_.at(i);
        bool fits = true;
        for (const QString& w : words)
            fits = fits && haystacks_.at(i).contains(w);
        if (!fits)
            continue;
        auto* row = new QListWidgetItem(item.title, list_);
        row->setData(Qt::UserRole, item.detail);
        row->setData(Qt::UserRole + 1, i);
    }
    if (list_->count() == 0) {
        auto* row = new QListWidgetItem(typix::tr("picker.empty"), list_);
        row->setFlags(Qt::NoItemFlags);
        row->setData(Qt::UserRole + 1, -1);
    } else {
        list_->setCurrentRow(0);
    }
    const int rows = qBound(1, int(list_->count()), kVisibleRows);
    list_->setFixedHeight(rows * kRowHeight + 12);
    adjustSize();
}

bool Picker::handleKey(int key)
{
    const int row = list_->currentRow();
    switch (key) {
    case Qt::Key_Down:
        if (row + 1 < list_->count())
            list_->setCurrentRow(row + 1);
        return true;
    case Qt::Key_Up:
        if (row > 0)
            list_->setCurrentRow(row - 1);
        return true;
    case Qt::Key_PageDown:
        list_->setCurrentRow(qMin(int(list_->count()) - 1, row + kVisibleRows));
        return true;
    case Qt::Key_PageUp:
        list_->setCurrentRow(qMax(0, row - kVisibleRows));
        return true;
    case Qt::Key_Return:
    case Qt::Key_Enter:
        if (QListWidgetItem* item = list_->currentItem())
            finish(item->data(Qt::UserRole + 1).toInt());
        return true;
    case Qt::Key_Escape:
        finish(-1);
        return true;
    default:
        return false;
    }
}

bool Picker::eventFilter(QObject* watched, QEvent* event)
{
    // Keys that arrive the ordinary way, when the list has the focus after all.
    if (watched == edit_ && event->type() == QEvent::KeyPress && handleKey(static_cast<QKeyEvent*>(event)->key()))
        return true;
    return QWidget::eventFilter(watched, event);
}

Picker* Picker::current_ = nullptr;

void Picker::key(int key, const QString& text)
{
    Picker* p = current_;
    if (!p || p->done_ || p->handleKey(key))
        return;
    if (key == Qt::Key_Backspace)
        p->edit_->backspace();
    else if (!text.isEmpty() && text.at(0).isPrint())
        p->edit_->insert(text);
}

void Picker::click()
{
    Picker* p = current_;
    if (p && !p->done_ && !p->frameGeometry().contains(QCursor::pos()))
        p->finish(-1);
}

void Picker::finish(int index)
{
    if (done_)
        return;
    done_ = true;
    result_ = index;
    hide();
    if (loop_)
        loop_->quit();
}

QImage Picker::snapshot(const QString& placeholder, const QList<Item>& items, const QString& filter)
{
    Picker picker(placeholder, items);
    picker.edit_->setText(filter);
    picker.adjustSize();
    return picker.grab().toImage();
}

int Picker::pick(const QString& placeholder, const QList<Item>& items)
{
    Picker picker(placeholder, items);
    QScreen* screen = QGuiApplication::screenAt(QCursor::pos());
    if (!screen)
        screen = QGuiApplication::primaryScreen();
    const QRect area = screen->availableGeometry();
    picker.adjustSize();
    picker.move(area.center().x() - picker.width() / 2, area.top() + area.height() / 4);
    picker.show();
    picker.raise();
    current_ = &picker;

    QEventLoop loop;
    picker.loop_ = &loop;
    if (!picker.done_)
        loop.exec();
    current_ = nullptr;
    return picker.result_;
}

}  // namespace typix
