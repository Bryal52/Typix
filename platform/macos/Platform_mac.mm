#include "Platform.h"

#import <AppKit/AppKit.h>
#import <ApplicationServices/ApplicationServices.h>
#import <Carbon/Carbon.h>

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QThread>
#include <QWidget>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <thread>

namespace typix::platform {

namespace {

// Marks Typix's own key events so the listener lets them through unnoticed.
const int64_t kOwnEvent = 0x54595058;  // "TYPX"

// Seconds without a sign of life from the open list before the keyboard is given back.
const double kCaptureLimit = 5;

const CGEventFlags kModMask = kCGEventFlagMaskCommand | kCGEventFlagMaskControl
                              | kCGEventFlagMaskAlternate | kCGEventFlagMaskShift;

// Key codes of the US layout: the physical keys, whatever layout is active.
int keyCode(const QString& name)
{
    static const QHash<QString, int> codes = {
        {"A", 0}, {"S", 1}, {"D", 2}, {"F", 3}, {"H", 4}, {"G", 5}, {"Z", 6}, {"X", 7}, {"C", 8},
        {"V", 9}, {"B", 11}, {"Q", 12}, {"W", 13}, {"E", 14}, {"R", 15}, {"Y", 16}, {"T", 17},
        {"1", 18}, {"2", 19}, {"3", 20}, {"4", 21}, {"6", 22}, {"5", 23}, {"=", 24}, {"9", 25},
        {"7", 26}, {"-", 27}, {"8", 28}, {"0", 29}, {"]", 30}, {"O", 31}, {"U", 32}, {"[", 33},
        {"I", 34}, {"P", 35}, {"ENTER", 36}, {"RETURN", 36}, {"L", 37}, {"J", 38}, {"'", 39},
        {"K", 40}, {";", 41}, {"\\", 42}, {",", 43}, {"/", 44}, {"N", 45}, {"M", 46}, {".", 47},
        {"TAB", 48}, {"SPACE", 49}, {"`", 50}, {"BACKSPACE", 51}, {"ESC", 53}, {"INSERT", 114},
        {"F1", 122}, {"F2", 120}, {"F3", 99}, {"F4", 118}, {"F5", 96}, {"F6", 97}, {"F7", 98},
        {"F8", 100}, {"F9", 101}, {"F10", 109}, {"F11", 103}, {"F12", 111},
    };
    return codes.value(name, -1);
}

// "CMD+SHIFT+V" → modifier flags and key code; key -1 when it cannot be read or is "OFF".
struct Shortcut {
    CGEventFlags mods = 0;
    int key = -1;
};

Shortcut parseShortcut(const QString& text)
{
    Shortcut s;
    for (const QString& raw : text.toUpper().split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        if (part == QLatin1String("CMD") || part == QLatin1String("META") || part == QLatin1String("SUPER"))
            s.mods |= kCGEventFlagMaskCommand;
        else if (part == QLatin1String("CTRL"))
            s.mods |= kCGEventFlagMaskControl;
        else if (part == QLatin1String("ALT") || part == QLatin1String("OPTION"))
            s.mods |= kCGEventFlagMaskAlternate;
        else if (part == QLatin1String("SHIFT"))
            s.mods |= kCGEventFlagMaskShift;
        else
            s.key = keyCode(part);
    }
    return s;
}

// Device-dependent bits of one modifier key (left, right or both).
uint64_t toggleMask(const QString& text)
{
    const QString k = text.trimmed().toUpper();
    if (k == QLatin1String("CTRL")) return 0x0001 | 0x2000;
    if (k == QLatin1String("LEFT_CTRL")) return 0x0001;
    if (k == QLatin1String("RIGHT_CTRL")) return 0x2000;
    if (k == QLatin1String("SHIFT")) return 0x0002 | 0x0004;
    if (k == QLatin1String("LEFT_SHIFT")) return 0x0002;
    if (k == QLatin1String("RIGHT_SHIFT")) return 0x0004;
    if (k == QLatin1String("CMD") || k == QLatin1String("META")) return 0x0008 | 0x0010;
    if (k == QLatin1String("LEFT_CMD") || k == QLatin1String("LEFT_META")) return 0x0008;
    if (k == QLatin1String("RIGHT_CMD") || k == QLatin1String("RIGHT_META")) return 0x0010;
    if (k == QLatin1String("ALT") || k == QLatin1String("OPTION")) return 0x0020 | 0x0040;
    if (k == QLatin1String("LEFT_ALT") || k == QLatin1String("LEFT_OPTION")) return 0x0020;
    if (k == QLatin1String("RIGHT_ALT") || k == QLatin1String("RIGHT_OPTION")) return 0x0040;
    return 0;
}

bool resetsBuffer(int64_t code)
{
    switch (code) {
    case 123: case 124: case 125: case 126:  // arrows
    case 115: case 119: case 116: case 121:  // Home, End, Page Up, Page Down
    case 117: case 53:                       // forward delete, Esc
        return true;
    default:
        return false;
    }
}

}  // namespace

// --- KeyListener -------------------------------------------------------------------------------

struct KeyListener::Impl {
    KeyListener* owner = nullptr;
    std::thread thread;
    std::atomic<CFRunLoopRef> loop{nullptr};
    CFMachPortRef tap = nullptr;
    std::atomic<bool> running{false};
    std::atomic<uint64_t> searchMods{0};
    std::atomic<int> searchKey{-1};
    std::atomic<uint64_t> toggleBits{0};
    std::mutex filterMutex;
    KeyFilter filter;
    std::atomic<bool> next{false};
    std::atomic<bool> capture{false};
    std::atomic<double> captureSince{0};  // last sign of life from the open list
    std::set<int64_t> swallowed;  // keys whose press went to the list (listener thread only)
    // Toggle key state, touched only on the listener thread.
    uint64_t lastFlags = 0;
    double lastTogglePress = 0;
    bool otherKeySinceToggle = true;

    static CGEventRef callback(CGEventTapProxy, CGEventType type, CGEventRef event, void* ctx)
    {
        auto* self = static_cast<Impl*>(ctx);
        return self->handle(type, event);
    }

    CGEventRef handle(CGEventType type, CGEventRef event)
    {
        if (type == kCGEventTapDisabledByTimeout || type == kCGEventTapDisabledByUserInput) {
            if (tap)
                CGEventTapEnable(tap, true);
            return event;
        }
        if (CGEventGetIntegerValueField(event, kCGEventSourceUserData) == kOwnEvent)
            return event;

        // While the list is open its keys are Typix's. A key's release is kept back only when its
        // press was: the release of the trigger's last key, which comes after the list opened,
        // must still reach the application, or it thinks the key is held down.
        if (capture && CFAbsoluteTimeGetCurrent() - captureSince.load() > kCaptureLimit)
            capture = false;  // the keyboard never stays Typix's for good, even if it hangs
        if (type == kCGEventKeyDown || type == kCGEventKeyUp) {
            const int64_t code = CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode);
            if (type == kCGEventKeyDown && capture) {
                swallowed.insert(code);
                captured(event);
                return nullptr;
            }
            if (type == kCGEventKeyDown)
                swallowed.erase(code);  // its release got lost (app switch): forget it
            if (type == kCGEventKeyUp)
                return swallowed.erase(code) ? nullptr : event;
        }

        switch (type) {
        case kCGEventLeftMouseDown:
        case kCGEventRightMouseDown:
        case kCGEventOtherMouseDown:
            forget();
            return event;
        case kCGEventFlagsChanged:
            flagsChanged(CGEventGetFlags(event));
            return event;
        case kCGEventKeyDown:
            break;
        default:
            return event;
        }

        otherKeySinceToggle = true;
        const int64_t code = CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode);
        const CGEventFlags mods = CGEventGetFlags(event) & kModMask;
        if (searchKey.load() >= 0 && code == searchKey.load() && mods == searchMods.load()) {
            emit owner->searchShortcut();
            return nullptr;  // the shortcut does not reach the application
        }
        if (mods & (kCGEventFlagMaskCommand | kCGEventFlagMaskControl)) {
            forget();
            return event;
        }
        if (code == 51) {
            {
                std::lock_guard lock(filterMutex);
                filter.backspace();
            }
            emit owner->backspace();
            return event;
        }
        if (resetsBuffer(code)) {
            forget();
            return event;
        }
        UniChar chars[8];
        UniCharCount length = 0;
        CGEventKeyboardGetUnicodeString(event, 8, &length, chars);
        QString text;
        for (UniCharCount i = 0; i < length; ++i) {
            QChar c(chars[i]);
            if (c == QLatin1Char('\r'))
                c = QLatin1Char('\n');
            if (c.unicode() < 0x20 && c != QLatin1Char('\n') && c != QLatin1Char('\t'))
                continue;
            if (c.unicode() == 0x7f)
                continue;
            text += c;
        }
        report(text);
        return event;
    }

    void report(const QString& text)
    {
        if (text.isEmpty())
            return;
        QString wanted;
        {
            std::lock_guard lock(filterMutex);
            wanted = filter.typed(text);
        }
        if (next.exchange(false) && wanted.isEmpty())
            wanted = text;
        if (!wanted.isEmpty())
            emit owner->typed(wanted);
    }

    // A click, an arrow, a shortcut: what was typed before is no beginning of a trigger.
    void forget()
    {
        {
            std::lock_guard lock(filterMutex);
            filter.reset();
        }
        emit owner->reset();
    }

    void captured(CGEventRef event)
    {
        if (CGEventGetFlags(event) & (kCGEventFlagMaskCommand | kCGEventFlagMaskControl))
            return;
        int key = 0;
        switch (CGEventGetIntegerValueField(event, kCGKeyboardEventKeycode)) {
        case 126: key = Qt::Key_Up; break;
        case 125: key = Qt::Key_Down; break;
        case 116: key = Qt::Key_PageUp; break;
        case 121: key = Qt::Key_PageDown; break;
        case 36: case 76: key = Qt::Key_Return; break;
        case 53: key = Qt::Key_Escape; break;
        case 51: key = Qt::Key_Backspace; break;
        default: break;
        }
        QString text;
        if (!key) {
            UniChar chars[8];
            UniCharCount length = 0;
            CGEventKeyboardGetUnicodeString(event, 8, &length, chars);
            text = QString::fromUtf16(reinterpret_cast<const char16_t*>(chars), length);
        }
        emit owner->capturedKey(key, text);
    }

    void flagsChanged(uint64_t flags)
    {
        const uint64_t mask = toggleBits.load();
        const uint64_t pressed = flags & ~lastFlags;
        lastFlags = flags;
        if (!mask || !(pressed & mask))
            return;
        const double now = CFAbsoluteTimeGetCurrent();
        if (!otherKeySinceToggle && now - lastTogglePress < 0.35) {
            lastTogglePress = 0;
            otherKeySinceToggle = true;
            emit owner->toggleKey();
            return;
        }
        lastTogglePress = now;
        otherKeySinceToggle = false;
    }

    void run(std::atomic<int>* result)
    {
        const CGEventMask mask = CGEventMaskBit(kCGEventKeyDown) | CGEventMaskBit(kCGEventKeyUp)
                                 | CGEventMaskBit(kCGEventFlagsChanged)
                                 | CGEventMaskBit(kCGEventLeftMouseDown) | CGEventMaskBit(kCGEventRightMouseDown)
                                 | CGEventMaskBit(kCGEventOtherMouseDown);
        tap = CGEventTapCreate(kCGSessionEventTap, kCGHeadInsertEventTap, kCGEventTapOptionDefault, mask,
                               &Impl::callback, this);
        if (!tap) {
            result->store(0);
            return;
        }
        CFRunLoopSourceRef source = CFMachPortCreateRunLoopSource(kCFAllocatorDefault, tap, 0);
        loop = CFRunLoopGetCurrent();
        CFRunLoopAddSource(loop, source, kCFRunLoopCommonModes);
        CGEventTapEnable(tap, true);
        running = true;
        result->store(1);
        CFRunLoopRun();
        running = false;
        CGEventTapEnable(tap, false);
        CFRunLoopRemoveSource(loop, source, kCFRunLoopCommonModes);
        CFRelease(source);
        CFRelease(tap);
        tap = nullptr;
        loop = nullptr;
    }
};

KeyListener::KeyListener(QObject* parent) : QObject(parent), d(std::make_unique<Impl>())
{
    d->owner = this;
}

KeyListener::~KeyListener()
{
    if (CFRunLoopRef loop = d->loop.load())
        CFRunLoopStop(loop);
    if (d->thread.joinable())
        d->thread.join();
}

bool KeyListener::start()
{
    if (d->running)
        return true;
    if (d->thread.joinable())
        d->thread.join();
    std::atomic<int> result{-1};
    d->thread = std::thread([this, &result] { d->run(&result); });
    while (result.load() < 0)
        QThread::msleep(5);
    if (result.load() == 0) {
        d->thread.join();
        return false;
    }
    return true;
}

bool KeyListener::simulate(int keyCode, unsigned long long flags, const QString& text)
{
    bool passed = true;
    for (bool down : {true, false}) {
        CGEventRef e = CGEventCreateKeyboardEvent(nullptr, CGKeyCode(keyCode), down);
        CGEventSetFlags(e, flags);
        CGEventKeyboardSetUnicodeString(e, text.size(), reinterpret_cast<const UniChar*>(text.utf16()));
        const bool kept = d->handle(down ? kCGEventKeyDown : kCGEventKeyUp, e) != nullptr;
        passed = down ? kept : passed;
        CFRelease(e);
    }
    return passed;
}

bool KeyListener::running() const
{
    return d->running;
}

void KeyListener::setSearchShortcut(const QString& shortcut)
{
    const Shortcut s = parseShortcut(shortcut);
    d->searchMods = s.mods;
    d->searchKey = s.key;
}

void KeyListener::setToggleKey(const QString& key)
{
    d->toggleBits = toggleMask(key);
}

void KeyListener::setInterest(const KeyInterest& interest)
{
    std::lock_guard lock(d->filterMutex);
    d->filter.setInterest(interest);
}

void KeyListener::reportNext()
{
    d->next = true;
}

void KeyListener::setCapture(bool on)
{
    d->captureSince = CFAbsoluteTimeGetCurrent();
    d->capture = on;
}

// --- Injection ---------------------------------------------------------------------------------

namespace {

void pause(int ms)
{
    if (ms > 0)
        QThread::msleep(ms);
}

CGEventSourceRef eventSource()
{
    static CGEventSourceRef source = CGEventSourceCreate(kCGEventSourceStatePrivate);
    return source;
}

void post(CGEventRef e, CGEventFlags flags)
{
    CGEventSetFlags(e, flags);
    CGEventSetIntegerValueField(e, kCGEventSourceUserData, kOwnEvent);
    CGEventPost(kCGHIDEventTap, e);
    CFRelease(e);
}

void tapKey(CGKeyCode code, CGEventFlags flags, int delay)
{
    post(CGEventCreateKeyboardEvent(eventSource(), code, true), flags);
    pause(delay);
    post(CGEventCreateKeyboardEvent(eventSource(), code, false), flags);
    pause(delay);
}

void typeChunk(const QString& chunk, int delay)
{
    const auto* data = reinterpret_cast<const UniChar*>(chunk.utf16());
    CGEventRef down = CGEventCreateKeyboardEvent(eventSource(), 0, true);
    CGEventKeyboardSetUnicodeString(down, chunk.size(), data);
    post(down, 0);
    pause(delay);
    CGEventRef up = CGEventCreateKeyboardEvent(eventSource(), 0, false);
    CGEventKeyboardSetUnicodeString(up, chunk.size(), data);
    post(up, 0);
    pause(delay);
}

void typeText(const QString& text, const Settings& s)
{
    const int keyDelay = qMax(1, s.keyDelay);
    QString chunk;
    auto flush = [&] {
        if (!chunk.isEmpty()) {
            typeChunk(chunk, keyDelay);
            chunk.clear();
            pause(s.injectDelay);
        }
    };
    for (qsizetype i = 0; i < text.size(); ++i) {
        const QChar c = text.at(i);
        if (c == QLatin1Char('\n') || c == QLatin1Char('\t')) {
            flush();
            tapKey(c == QLatin1Char('\n') ? 36 : 48, 0, keyDelay);
            continue;
        }
        if (c == QLatin1Char('\r'))
            continue;
        // Up to 20 UTF-16 units per event; a surrogate pair stays together.
        if (chunk.size() >= 20 && !(c.isLowSurrogate()))
            flush();
        chunk += c;
    }
    flush();
}

// Waits while Shift, Ctrl, Option or Cmd is still held from typing the trigger.
void waitForModifiers()
{
    for (int i = 0; i < 100; ++i) {
        if (!(CGEventSourceFlagsState(kCGEventSourceStateHIDSystemState) & kModMask))
            return;
        QThread::msleep(10);
    }
}

using SavedItems = NSArray<NSDictionary<NSPasteboardType, NSData*>*>;

SavedItems* saveClipboard(NSPasteboard* pb)
{
    NSMutableArray* items = [NSMutableArray array];
    for (NSPasteboardItem* item in pb.pasteboardItems) {
        NSMutableDictionary* types = [NSMutableDictionary dictionary];
        for (NSPasteboardType type in item.types) {
            if (NSData* data = [item dataForType:type])
                types[type] = data;
        }
        [items addObject:types];
    }
    return items;
}

// Empties the clipboard for content that stays on this Mac: without this, Universal Clipboard
// offers it to the person's iPhone, iPad and other Macs.
void clearForLocalUse(NSPasteboard* pb)
{
    [pb prepareForNewContentsWithOptions:NSPasteboardContentsCurrentHostOnly];
}

void restoreClipboard(NSPasteboard* pb, SavedItems* items)
{
    clearForLocalUse(pb);
    NSMutableArray* objects = [NSMutableArray array];
    for (NSDictionary<NSPasteboardType, NSData*>* types in items) {
        NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
        for (NSPasteboardType type in types)
            [item setData:types[type] forType:type];
        [objects addObject:item];
    }
    if (objects.count)
        [pb writeObjects:objects];
}

void pasteContent(const Injection& job)
{
    @autoreleasepool {
        NSPasteboard* pb = [NSPasteboard generalPasteboard];
        SavedItems* saved = job.settings.preserveClipboard ? saveClipboard(pb) : nil;
        clearForLocalUse(pb);
        NSPasteboardItem* item = [[NSPasteboardItem alloc] init];
        if (!job.imagePath.isEmpty()) {
            NSData* data = [NSData dataWithContentsOfFile:job.imagePath.toNSString()];
            NSImage* image = data ? [[NSImage alloc] initWithData:data] : nil;
            if (NSData* tiff = image.TIFFRepresentation)
                [item setData:tiff forType:NSPasteboardTypeTIFF];
            if ([job.imagePath.toLower().toNSString() hasSuffix:@".png"] && data)
                [item setData:data forType:NSPasteboardTypePNG];
        } else {
            if (!job.html.isEmpty())
                [item setString:job.html.toNSString() forType:NSPasteboardTypeHTML];
            [item setString:job.text.toNSString() forType:NSPasteboardTypeString];
        }
        // Only the text itself, as Espanso does: with an extra marker type on the clipboard
        // (org.nspasteboard.TransientType) Jira in the browser pasted the text twice.
        [pb writeObjects:@[ item ]];
        const NSInteger ours = pb.changeCount;

        Shortcut paste = parseShortcut(job.settings.pasteShortcut);
        if (paste.key < 0)
            paste = parseShortcut(QStringLiteral("CMD+V"));
        // The modifiers are pressed and released as keys of their own, as a person (and Espanso)
        // does: a lone V carrying the Command flag is handled twice by some web editors.
        const int delay = qMax(2, job.settings.keyDelay);
        const std::pair<CGEventFlags, CGKeyCode> modifierKeys[] = {
            {kCGEventFlagMaskCommand, 55}, {kCGEventFlagMaskShift, 56}, {kCGEventFlagMaskAlternate, 58},
            {kCGEventFlagMaskControl, 59}};
        CGEventFlags held = 0;
        for (const auto& [flag, code] : modifierKeys) {
            if (paste.mods & flag) {
                held |= flag;
                post(CGEventCreateKeyboardEvent(eventSource(), code, true), held);
                pause(delay);
            }
        }
        post(CGEventCreateKeyboardEvent(eventSource(), CGKeyCode(paste.key), true), held);
        pause(qMax(delay, job.settings.pasteKeyHold));
        post(CGEventCreateKeyboardEvent(eventSource(), CGKeyCode(paste.key), false), held);
        pause(delay);
        for (const auto& [flag, code] : modifierKeys) {
            if (paste.mods & flag) {
                held &= ~flag;
                post(CGEventCreateKeyboardEvent(eventSource(), code, false), held);
                pause(delay);
            }
        }
        for (int i = 0; i < job.cursorBack; ++i)
            tapKey(123, 0, 1);

        if (saved) {
            QThread::msleep(qMax(50, job.settings.restoreClipboardDelay));
            if (pb.changeCount == ours)
                restoreClipboard(pb, saved);
        }
    }
}

}  // namespace

void inject(const Injection& job)
{
    // Let the application receive the last key of the trigger before anything is removed.
    QThread::msleep(15);
    waitForModifiers();
    for (int i = 0; i < job.backspaces; ++i)
        tapKey(51, 0, std::max({1, job.settings.keyDelay, job.settings.backspaceDelay}));
    if (job.paste) {
        if (job.backspaces > 0)
            pause(job.settings.prePasteDelay);
        pasteContent(job);
        return;
    }
    typeText(job.text, job.settings);
    for (int i = 0; i < job.cursorBack; ++i)
        tapKey(123, 0, 1);
}

// --- System ------------------------------------------------------------------------------------

bool accessibilityTrusted(bool prompt)
{
    NSDictionary* options = @{(__bridge NSString*)kAXTrustedCheckOptionPrompt : @(prompt)};
    return AXIsProcessTrustedWithOptions((__bridge CFDictionaryRef)options);
}

void openAccessibilitySettings()
{
    [[NSWorkspace sharedWorkspace]
        openURL:[NSURL URLWithString:@"x-apple.systempreferences:com.apple.preference.security?Privacy_Accessibility"]];
}

bool canSendKeys()
{
    return CGPreflightPostEventAccess();
}

bool secureInputEnabled()
{
    return IsSecureEventInputEnabled();
}

// Applications whose text fields are the system's own. Everything else, browsers and Electron
// applications first of all, gets the careful pauses; config/<name>.yml can change that.
static bool usesPlainFields(NSString* bundleId)
{
    static NSSet* const ids = [NSSet setWithArray:@[
        @"com.apple.TextEdit", @"com.apple.Notes", @"com.apple.MobileSMS", @"com.apple.reminders",
        @"com.apple.iCal", @"com.apple.finder", @"com.apple.Spotlight", @"com.apple.Terminal",
        @"com.apple.dt.Xcode", @"ru.keepcoder.Telegram"
    ]];
    return bundleId && [ids containsObject:bundleId];
}

AppInfo frontApp(bool withTitle)
{
    AppInfo info;
    @autoreleasepool {
        NSRunningApplication* app = [NSWorkspace sharedWorkspace].frontmostApplication;
        if (!app)
            return info;
        info.bundleId = QString::fromNSString(app.bundleIdentifier ?: @"");
        info.plain = usesPlainFields(app.bundleIdentifier);
        info.exec = QString::fromNSString(app.executableURL.path ?: @"");
        if (!withTitle)
            return info;
        AXUIElementRef element = AXUIElementCreateApplication(app.processIdentifier);
        AXUIElementSetMessagingTimeout(element, 0.5);  // a hung application must not hold Typix up
        CFTypeRef window = nullptr;
        if (AXUIElementCopyAttributeValue(element, kAXFocusedWindowAttribute, &window) == kAXErrorSuccess && window) {
            CFTypeRef title = nullptr;
            if (AXUIElementCopyAttributeValue((AXUIElementRef)window, kAXTitleAttribute, &title) == kAXErrorSuccess
                && title) {
                if (CFGetTypeID(title) == CFStringGetTypeID())
                    info.title = QString::fromCFString((CFStringRef)title);
                CFRelease(title);
            }
            CFRelease(window);
        }
        CFRelease(element);
    }
    return info;
}

qint64 frontTarget()
{
    // Asked from the system each time: NSWorkspace's answer only changes when the main thread
    // gets to its run loop, and Typix waits for the front application on that very thread.
    AXUIElementRef system = AXUIElementCreateSystemWide();
    AXUIElementSetMessagingTimeout(system, 0.5);
    CFTypeRef focused = nullptr;
    pid_t pid = 0;
    if (AXUIElementCopyAttributeValue(system, kAXFocusedApplicationAttribute, &focused) == kAXErrorSuccess && focused) {
        AXUIElementGetPid((AXUIElementRef)focused, &pid);
        CFRelease(focused);
    }
    CFRelease(system);
    if (pid)
        return pid;
    NSRunningApplication* app = [NSWorkspace sharedWorkspace].frontmostApplication;
    return app ? app.processIdentifier : 0;
}

void activateSelf()
{
    [NSApp unhide:nil];
    if (@available(macOS 14.0, *))
        [NSApp activate];
    else
        [NSApp activateIgnoringOtherApps:YES];
}

void activateTarget(qint64 pid)
{
    if (frontTarget() == pid)
        return;  // the floating list never took it away
    NSRunningApplication* app = [NSRunningApplication runningApplicationWithProcessIdentifier:pid_t(pid)];
    if (!app)
        return;
    // Since macOS 14 an application may only hand activation over, not take it for another one.
    if (@available(macOS 14.0, *))
        [NSApp yieldActivationToApplication:app];
    [app activateWithOptions:NSApplicationActivateAllWindows];
}

// --- Launch at login: a LaunchAgent, like Espanso's service ------------------------------------

namespace {

QString agentPath()
{
    return QDir::homePath() + QStringLiteral("/Library/LaunchAgents/com.umid.typix.plist");
}

QString executablePath()
{
    return QString::fromNSString(NSBundle.mainBundle.executablePath ?: @"");
}

}  // namespace

bool launchAtLogin()
{
    return QFileInfo::exists(agentPath());
}

void setLaunchAtLogin(bool on)
{
    if (!on) {
        QFile::remove(agentPath());
        return;
    }
    QDir().mkpath(QFileInfo(agentPath()).path());
    QFile f(agentPath());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate))
        return;
    const QString exe = executablePath().toHtmlEscaped();
    f.write(QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "    <key>Label</key>\n"
        "    <string>com.umid.typix</string>\n"
        "    <key>ProgramArguments</key>\n"
        "    <array>\n"
        "        <string>%1</string>\n"
        "    </array>\n"
        "    <key>RunAtLoad</key>\n"
        "    <true/>\n"
        "    <key>ProcessType</key>\n"
        "    <string>Interactive</string>\n"
        "</dict>\n"
        "</plist>\n").arg(exe).toUtf8());
}

void openInEditor(const QString& path)
{
    NSURL* url = [NSURL fileURLWithPath:path.toNSString()];
    NSWorkspace* workspace = [NSWorkspace sharedWorkspace];
    if ([workspace URLForApplicationToOpenURL:url]) {
        [workspace openURL:url];
        return;
    }
    if (NSURL* textEdit = [workspace URLForApplicationWithBundleIdentifier:@"com.apple.TextEdit"])
        [workspace openURLs:@[ url ]
                withApplicationAtURL:textEdit
                       configuration:[NSWorkspaceOpenConfiguration configuration]
                   completionHandler:nil];
}

}  // namespace typix::platform
