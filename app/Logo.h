#pragma once
// The Typix mark "{T}": the braces of {{variables}} around the letter T. Drawn in code so the
// app icon and the menu bar icon always match.

#include <QIcon>
#include <QImage>

namespace typix {

// Full-colour application icon on a transparent square of size × size pixels.
QImage appIcon(int size);
// Monochrome template icon for the menu bar; paused is drawn faded.
QIcon trayIcon(bool paused);

}  // namespace typix
