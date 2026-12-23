#pragma once
// Turns a snippet into the text to insert: fills {{variables}}, applies case propagation, finds $|$.

#include "Model.h"

#include <QHash>
#include <optional>

namespace typix {

// What rendering needs from the outside world. The app answers with real windows and the
// clipboard; tests answer with fixed values.
class RenderHost {
public:
    virtual ~RenderHost() = default;
    virtual QString clipboardText() = 0;
    // Shows a list and returns the chosen index, or nothing when the person cancelled.
    virtual std::optional<int> choose(const QString& title, const QStringList& labels) = 0;
};

struct Rendered {
    bool cancelled = false;
    QString text;        // plain text, or HTML / Markdown source when format says so
    Match::Format format = Match::Format::Text;
    QString imagePath;
    int cursorBack = 0;  // characters to go left after inserting ($|$)
};

class Renderer {
public:
    Renderer(const Config& config, RenderHost& host);

    // No shell or script variable runs at all: for when the network ban could not be switched on.
    static void setCommandsOff(bool off);

    // typed: what was actually typed for the trigger (for propagate_case);
    // captures: named groups of a regex trigger.
    Rendered render(const Match& match, const QString& typed = {}, const QHash<QString, QString>& captures = {});

    // First line of the snippet with plain-text globals filled in, for the lists.
    // Nothing runs: commands and choices stay as {{name}}.
    QString preview(const Match& match);

    // Value of one global variable, as {{name}} would give it ("" and false when there is none).
    std::optional<QString> global(const QString& name);

    QStringList warnings;  // unknown variables, failing commands …

private:
    struct Scope;
    std::optional<QString> resolve(const QString& name, Scope& scope, int depth);
    QString fill(const QString& text, Scope& scope, int depth);
    // How a shell refers to an environment variable: "$X", $env:X, !X!.
    enum class Shell { Posix, PowerShell, Cmd };
    // A shell command with every {{name}} turned into a reference to the variable TYPIX_NAME,
    // whose value goes through the environment: the shell never reads a value as code.
    QString fillCommand(const QString& text, Scope& scope, int depth, Shell shell);
    QVariant fillParams(const QVariant& value, Scope& scope, int depth);
    std::optional<QString> evaluate(const VarDef& var, Scope& scope, int depth);

    const Config& config_;
    RenderHost& host_;
    QHash<QString, const VarDef*> globals_;
    bool cancelled_ = false;
};

// Graphemes as an application sees them: what one Backspace removes.
int visibleLength(const QString& text);

// propagate_case: ":Hi" → "Hello", ":HI" → "HELLO".
QString applyCase(const QString& text, const QString& trigger, const QString& typed, const QString& style);

}  // namespace typix
