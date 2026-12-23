#pragma once

#include "Model.h"

namespace typix {

// ~/Library/Application Support/Typix (%APPDATA%\Typix on Windows), or $TYPIX_HOME when it is set.
QString defaultRoot();

// Reads root/config, root/globals.yml and root/match. Mistakes go to Config::errors with the
// file and line; everything that could be read is still used.
Config loadConfig(const QString& root);

// Only config/default.yml: enough to know the language before anything else is read.
Settings loadSettings(const QString& root);

// What the frontmost application looks like, for the filters of app-specific configs.
struct AppInfo {
    bool plain = false;  // known to use the system's own text fields, which keep up with fast keys
    QString exec;      // full path of the executable
    QString bundleId;  // com.apple.Safari
    QString title;     // focused window title
};

// default.yml settings with the overrides of every app config whose filters fit the app.
// The pauses are settled for that application as well.
Settings settingsFor(const Config& config, const AppInfo& app);

}  // namespace typix
