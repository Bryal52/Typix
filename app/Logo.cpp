#include "Logo.h"

#include <QLinearGradient>
#include <QPainter>
#include <QPainterPath>
#include <QPixmap>

namespace typix {

namespace {

// One brace "{" (mirror = "}") whose stem runs along x = stem.
QPainterPath brace(qreal stem, qreal top, qreal bottom, qreal width, bool mirror)
{
    const qreal dir = mirror ? -1 : 1;
    const qreal half = width / 2;
    const qreal mid = (top + bottom) / 2;
    QPainterPath p;
    p.moveTo(stem + dir * half, top);
    p.quadTo(stem, top, stem, top + half);
    p.lineTo(stem, mid - half);
    p.quadTo(stem, mid, stem - dir * half, mid);
    p.quadTo(stem, mid, stem, mid + half);
    p.lineTo(stem, bottom - half);
    p.quadTo(stem, bottom, stem + dir * half, bottom);
    return p;
}

// "{T}" inside the square box.
void paintMark(QPainter& p, const QRectF& box, const QColor& braces, const QColor& letter, qreal stroke)
{
    const qreal s = box.width();
    const qreal cy = box.center().y();
    const qreal h = 0.66 * s;
    const qreal w = 0.17 * s;
    QPen pen(braces, stroke * s, Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin);
    p.setPen(pen);
    p.setBrush(Qt::NoBrush);
    p.drawPath(brace(box.left() + 0.14 * s, cy - h / 2, cy + h / 2, w, false));
    p.drawPath(brace(box.right() - 0.14 * s, cy - h / 2, cy + h / 2, w, true));

    const qreal barW = 0.40 * s;
    const qreal thick = 0.105 * s;
    const qreal height = 0.50 * s;
    const qreal top = cy - height / 2;
    const qreal r = 0.025 * s;
    QPainterPath t;
    t.setFillRule(Qt::WindingFill);
    t.addRoundedRect(QRectF(box.center().x() - barW / 2, top, barW, thick), r, r);
    t.addRoundedRect(QRectF(box.center().x() - thick / 2, top, thick, height), r, r);
    p.setPen(Qt::NoPen);
    p.setBrush(letter);
    p.drawPath(t.simplified());
}

}  // namespace

QImage appIcon(int size)
{
    QImage img(size, size, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    QPainter p(&img);
    p.setRenderHint(QPainter::Antialiasing);
    p.scale(size / 1024.0, size / 1024.0);

    // macOS icon grid: an 824 px body centred on the 1024 px canvas.
    const QRectF body(100, 100, 824, 824);
    const qreal radius = 185;
    for (int i = 0; i < 14; ++i) {  // soft shadow under the body
        p.setPen(Qt::NoPen);
        p.setBrush(QColor(0, 0, 0, 5));
        p.drawRoundedRect(body.adjusted(-i, 10 - i + 6, i, i + 16), radius + i, radius + i);
    }
    QLinearGradient bg(body.topLeft(), body.bottomRight());
    bg.setColorAt(0.0, QColor(0x2d, 0xd4, 0xbf));
    bg.setColorAt(0.55, QColor(0x0d, 0x94, 0x88));
    bg.setColorAt(1.0, QColor(0x13, 0x4e, 0x4a));
    p.setBrush(bg);
    p.drawRoundedRect(body, radius, radius);

    QLinearGradient gloss(body.topLeft(), QPointF(body.left(), body.center().y()));
    gloss.setColorAt(0.0, QColor(255, 255, 255, 46));
    gloss.setColorAt(1.0, QColor(255, 255, 255, 0));
    p.setBrush(gloss);
    p.drawRoundedRect(body, radius, radius);
    p.setPen(QPen(QColor(255, 255, 255, 40), 3));
    p.setBrush(Qt::NoBrush);
    p.drawRoundedRect(body.adjusted(1.5, 1.5, -1.5, -1.5), radius - 1.5, radius - 1.5);

    const QRectF markBox = body.adjusted(130, 130, -130, -130);
    // A faint shadow under the mark lifts it off the background.
    p.save();
    p.translate(0, 14);
    paintMark(p, markBox, QColor(0, 40, 36, 70), QColor(0, 40, 36, 70), 0.085);
    p.restore();
    paintMark(p, markBox, QColor(0x99, 0xf6, 0xe4), Qt::white, 0.085);
    return img;
}

static QIcon drawTrayIcon(bool paused);

QIcon trayIcon(bool paused)
{
    static const QIcon icons[2] = {drawTrayIcon(false), drawTrayIcon(true)};
    return icons[paused ? 1 : 0];
}

static QIcon drawTrayIcon(bool paused)
{
#ifndef Q_OS_MACOS
    // The Windows taskbar has no template icons: the colour logo, faded while paused.
    QImage img = appIcon(80).copy(8, 8, 64, 64);  // the tile without the macOS margin
    if (paused) {
        QPainter p(&img);
        p.setCompositionMode(QPainter::CompositionMode_DestinationIn);
        p.fillRect(img.rect(), QColor(0, 0, 0, 110));
    }
    return QIcon(QPixmap::fromImage(img));
#endif
    const int px = 36;  // 18 pt at 2x
    QPixmap pm(px, px);
    pm.fill(Qt::transparent);
    QPainter p(&pm);
    p.setRenderHint(QPainter::Antialiasing);
    const QColor ink(0, 0, 0, paused ? 90 : 255);
    paintMark(p, QRectF(1, 1, px - 2, px - 2), ink, ink, 0.10);
    p.end();
    pm.setDevicePixelRatio(2);
    QIcon icon(pm);
    icon.setIsMask(true);
    return icon;
}

}  // namespace typix
