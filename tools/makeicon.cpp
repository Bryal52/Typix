// makeicon <out.png> [size] [out.ico] — draws the Typix application icon (the .ico is for Windows).
#include "Logo.h"

#include <QGuiApplication>

int main(int argc, char** argv)
{
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QGuiApplication app(argc, argv);
    if (argc < 2)
        return 2;
    const int size = argc > 2 ? QByteArray(argv[2]).toInt() : 1024;
    if (!typix::appIcon(size).save(QString::fromLocal8Bit(argv[1])))
        return 1;
    // Windows has no rounded-square grid: the tile fills the whole .ico.
    if (argc > 3) {
        const QImage tile = typix::appIcon(320).copy(31, 31, 258, 258).scaled(256, 256, Qt::IgnoreAspectRatio, Qt::SmoothTransformation);
        if (!tile.save(QString::fromLocal8Bit(argv[3]), "ICO"))
            return 1;
    }
    return 0;
}
