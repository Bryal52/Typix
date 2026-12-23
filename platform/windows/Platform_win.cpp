#include "Platform.h"

#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <shellapi.h>

#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHash>
#include <QImage>
#include <QProcess>
#include <QSettings>
#include <QThread>
#include <QUrl>
#include <QWindow>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <set>
#include <thread>
#include <vector>

namespace typix::platform {

namespace {

// Marks Typix's own input so the keyboard hook lets it through unnoticed.
const ULONG_PTR kOwnEvent = 0x54595058;  // "TYPX"

enum Mod : unsigned { ModCtrl = 1, ModAlt = 2, ModShift = 4, ModWin = 8 };

bool down(int vk)
{
    return GetAsyncKeyState(vk) & 0x8000;
}

unsigned currentMods()
{
    unsigned m = 0;
    if (down(VK_CONTROL)) m |= ModCtrl;
    if (down(VK_MENU)) m |= ModAlt;
    if (down(VK_SHIFT)) m |= ModShift;
    if (down(VK_LWIN) || down(VK_RWIN)) m |= ModWin;
    return m;
}

int keyCode(const QString& name)
{
    if (name.size() == 1) {
        const QChar c = name.at(0);
        if ((c >= QLatin1Char('A') && c <= QLatin1Char('Z')) || (c >= QLatin1Char('0') && c <= QLatin1Char('9')))
            return c.unicode();
    }
    static const QHash<QString, int> codes = {
        {"SPACE", VK_SPACE}, {"ENTER", VK_RETURN}, {"RETURN", VK_RETURN}, {"TAB", VK_TAB}, {"ESC", VK_ESCAPE},
        {"BACKSPACE", VK_BACK}, {"INSERT", VK_INSERT}, {"F1", VK_F1}, {"F2", VK_F2}, {"F3", VK_F3}, {"F4", VK_F4},
        {"F5", VK_F5}, {"F6", VK_F6}, {"F7", VK_F7}, {"F8", VK_F8}, {"F9", VK_F9}, {"F10", VK_F10},
        {"F11", VK_F11}, {"F12", VK_F12},
    };
    return codes.value(name, -1);
}

struct Shortcut {
    unsigned mods = 0;
    int key = -1;
};

// "CTRL+SHIFT+V"; CMD / META mean Ctrl here, so a config written on a Mac still works.
Shortcut parseShortcut(const QString& text)
{
    Shortcut s;
    for (const QString& raw : text.toUpper().split(QLatin1Char('+'), Qt::SkipEmptyParts)) {
        const QString part = raw.trimmed();
        if (part == QLatin1String("CTRL") || part == QLatin1String("CMD") || part == QLatin1String("META"))
            s.mods |= ModCtrl;
        else if (part == QLatin1String("ALT") || part == QLatin1String("OPTION"))
            s.mods |= ModAlt;
        else if (part == QLatin1String("SHIFT"))
            s.mods |= ModShift;
        else if (part == QLatin1String("SUPER") || part == QLatin1String("WIN"))
            s.mods |= ModWin;
        else
            s.key = keyCode(part);
    }
    return s;
}

// Virtual keys of one modifier (left, right or both) for the toggle key.
std::vector<int> toggleKeys(const QString& text)
{
    const QString k = text.trimmed().toUpper();
    if (k == QLatin1String("CTRL")) return {VK_LCONTROL, VK_RCONTROL};
    if (k == QLatin1String("LEFT_CTRL")) return {VK_LCONTROL};
    if (k == QLatin1String("RIGHT_CTRL")) return {VK_RCONTROL};
    if (k == QLatin1String("SHIFT")) return {VK_LSHIFT, VK_RSHIFT};
    if (k == QLatin1String("LEFT_SHIFT")) return {VK_LSHIFT};
    if (k == QLatin1String("RIGHT_SHIFT")) return {VK_RSHIFT};
    if (k == QLatin1String("ALT") || k == QLatin1String("OPTION")) return {VK_LMENU, VK_RMENU};
    if (k == QLatin1String("LEFT_ALT")) return {VK_LMENU};
    if (k == QLatin1String("RIGHT_ALT")) return {VK_RMENU};
    if (k == QLatin1String("META") || k == QLatin1String("CMD") || k == QLatin1String("WIN")) return {VK_LWIN, VK_RWIN};
    if (k == QLatin1String("LEFT_META") || k == QLatin1String("LEFT_WIN")) return {VK_LWIN};
    if (k == QLatin1String("RIGHT_META") || k == QLatin1String("RIGHT_WIN")) return {VK_RWIN};
    return {};
}

bool isModifier(DWORD vk)
{
    switch (vk) {
    case VK_SHIFT: case VK_LSHIFT: case VK_RSHIFT:
    case VK_CONTROL: case VK_LCONTROL: case VK_RCONTROL:
    case VK_MENU: case VK_LMENU: case VK_RMENU:
    case VK_LWIN: case VK_RWIN: case VK_CAPITAL:
        return true;
    default:
        return false;
    }
}

bool resetsBuffer(DWORD vk)
{
    switch (vk) {
    case VK_LEFT: case VK_RIGHT: case VK_UP: case VK_DOWN:
    case VK_HOME: case VK_END: case VK_PRIOR: case VK_NEXT:
    case VK_DELETE: case VK_ESCAPE:
        return true;
    default:
        return false;
    }
}

void sendKey(WORD vk, bool up)
{
    INPUT in = {};
    in.type = INPUT_KEYBOARD;
    in.ki.wVk = vk;
    in.ki.dwFlags = up ? KEYEVENTF_KEYUP : 0;
    if (vk == VK_LEFT || vk == VK_RIGHT || vk == VK_UP || vk == VK_DOWN || vk == VK_DELETE || vk == VK_HOME
        || vk == VK_END)
        in.ki.dwFlags |= KEYEVENTF_EXTENDEDKEY;
    in.ki.dwExtraInfo = kOwnEvent;
    SendInput(1, &in, sizeof(INPUT));
}

}  // namespace

// --- KeyListener -------------------------------------------------------------------------------

struct KeyListener::Impl {
    KeyListener* owner = nullptr;
    std::thread thread;
    std::atomic<DWORD> threadId{0};
    std::atomic<bool> running{false};
    std::atomic<unsigned> searchMods{0};
    std::atomic<int> searchKey{-1};
    std::atomic<int> toggleA{0}, toggleB{0};
    std::mutex filterMutex;
    KeyFilter filter;
    std::atomic<bool> next{false};
    std::atomic<bool> capture{false};
    std::atomic<ULONGLONG> captureSince{0};  // last sign of life from the open list
    std::set<DWORD> swallowed;  // keys whose press went to the list (hook thread only)
    // Toggle key state, touched only on the hook thread.
    std::vector<bool> held = std::vector<bool>(256, false);
    DWORD lastTogglePress = 0;
    bool otherKeySinceToggle = true;

    static Impl* current;

    static LRESULT CALLBACK keyboardProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION && current) {
            const auto* k = reinterpret_cast<const KBDLLHOOKSTRUCT*>(lParam);
            if (k->dwExtraInfo != kOwnEvent && current->key(wParam, *k))
                return 1;  // swallowed
        }
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    static LRESULT CALLBACK mouseProc(int code, WPARAM wParam, LPARAM lParam)
    {
        if (code == HC_ACTION && current
            && (wParam == WM_LBUTTONDOWN || wParam == WM_RBUTTONDOWN || wParam == WM_MBUTTONDOWN))
            current->forget();
        return CallNextHookEx(nullptr, code, wParam, lParam);
    }

    // True when the key must not reach the application.
    bool key(WPARAM message, const KBDLLHOOKSTRUCT& k)
    {
        const bool isDown = message == WM_KEYDOWN || message == WM_SYSKEYDOWN;
        const DWORD vk = k.vkCode;
        if (vk < 256 && isModifier(vk)) {
            if (isDown && !held[vk])
                modifierPressed(int(vk));
            held[vk] = isDown;
            return false;
        }
        if (capture && GetTickCount64() - captureSince.load() > 5000)
            capture = false;  // the keyboard never stays Typix's for good, even if it hangs
        // While the list is open its keys are Typix's; a release is kept back only when its press
        // was, so the release of the trigger's last key still reaches the application.
        if (isDown && capture) {
            swallowed.insert(vk);
            captured(vk, k);
            return true;
        }
        if (!isDown && swallowed.erase(vk))
            return true;
        if (isDown)
            swallowed.erase(vk);  // its release got lost: forget it
        if (!isDown)
            return false;
        otherKeySinceToggle = true;

        const unsigned mods = currentMods();
        if (searchKey.load() >= 0 && int(vk) == searchKey.load() && mods == searchMods.load()) {
            // An unassigned key between Alt down and up keeps Alt from opening the window menu.
            sendKey(0xE8, false);
            sendKey(0xE8, true);
            emit owner->searchShortcut();
            return true;
        }
        const bool altGr = (mods & ModCtrl) && (mods & ModAlt);  // Ctrl+Alt types characters on many layouts
        if (((mods & ModCtrl) && !altGr) || (mods & ModWin)) {
            forget();
            return false;
        }
        if (vk == VK_BACK) {
            {
                std::lock_guard lock(filterMutex);
                filter.backspace();
            }
            emit owner->backspace();
            return false;
        }
        if (resetsBuffer(vk)) {
            forget();
            return false;
        }

        const QString text = characters(vk, k);
        report(text);
        return false;
    }

    // The characters of a key in the layout of the window being typed into.
    static QString characters(DWORD vk, const KBDLLHOOKSTRUCT& k)
    {
        BYTE state[256] = {};
        auto mark = [&](int key) {
            if (down(key))
                state[key] = 0x80;
        };
        for (int key : {VK_SHIFT, VK_LSHIFT, VK_RSHIFT, VK_CONTROL, VK_LCONTROL, VK_RCONTROL, VK_MENU, VK_LMENU, VK_RMENU})
            mark(key);
        if (GetKeyState(VK_CAPITAL) & 1)
            state[VK_CAPITAL] = 1;
        const HWND front = GetForegroundWindow();
        const HKL layout = GetKeyboardLayout(GetWindowThreadProcessId(front, nullptr));
        wchar_t chars[8];
        // Flag 4: leaves the keyboard state alone, so dead keys keep working in the application.
        const int n = ToUnicodeEx(vk, k.scanCode, state, chars, 8, 4, layout);
        QString text;
        for (int i = 0; i < n; ++i) {
            QChar c(char16_t(chars[i]));
            if (c == QLatin1Char('\r'))
                c = QLatin1Char('\n');
            if ((c.unicode() < 0x20 && c != QLatin1Char('\n') && c != QLatin1Char('\t')) || c.unicode() == 0x7f)
                continue;
            text += c;
        }
        return text;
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

    void captured(DWORD vk, const KBDLLHOOKSTRUCT& k)
    {
        const unsigned mods = currentMods();
        if (((mods & ModCtrl) && !(mods & ModAlt)) || (mods & ModWin))
            return;
        int key = 0;
        switch (vk) {
        case VK_UP: key = Qt::Key_Up; break;
        case VK_DOWN: key = Qt::Key_Down; break;
        case VK_PRIOR: key = Qt::Key_PageUp; break;
        case VK_NEXT: key = Qt::Key_PageDown; break;
        case VK_RETURN: key = Qt::Key_Return; break;
        case VK_ESCAPE: key = Qt::Key_Escape; break;
        case VK_BACK: key = Qt::Key_Backspace; break;
        default: break;
        }
        emit owner->capturedKey(key, key ? QString() : characters(vk, k));
    }

    void modifierPressed(int vk)
    {
        if (vk != toggleA.load() && vk != toggleB.load())
            return;
        if (vk == 0)
            return;
        const DWORD now = GetTickCount();
        if (!otherKeySinceToggle && now - lastTogglePress < 350) {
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
        threadId = GetCurrentThreadId();
        HHOOK keyboard = SetWindowsHookExW(WH_KEYBOARD_LL, &Impl::keyboardProc, GetModuleHandleW(nullptr), 0);
        HHOOK mouse = SetWindowsHookExW(WH_MOUSE_LL, &Impl::mouseProc, GetModuleHandleW(nullptr), 0);
        if (!keyboard) {
            if (mouse)
                UnhookWindowsHookEx(mouse);
            result->store(0);
            return;
        }
        running = true;
        result->store(1);
        MSG msg;
        while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
        running = false;
        UnhookWindowsHookEx(keyboard);
        if (mouse)
            UnhookWindowsHookEx(mouse);
    }
};

KeyListener::Impl* KeyListener::Impl::current = nullptr;

KeyListener::KeyListener(QObject* parent) : QObject(parent), d(std::make_unique<Impl>())
{
    d->owner = this;
    Impl::current = d.get();
}

KeyListener::~KeyListener()
{
    if (DWORD id = d->threadId.load())
        PostThreadMessageW(id, WM_QUIT, 0, 0);
    if (d->thread.joinable())
        d->thread.join();
    Impl::current = nullptr;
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

bool KeyListener::simulate(int, unsigned long long, const QString&)
{
    return true;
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
    const std::vector<int> keys = toggleKeys(key);
    d->toggleA = keys.size() > 0 ? keys[0] : 0;
    d->toggleB = keys.size() > 1 ? keys[1] : 0;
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
    d->captureSince = GetTickCount64();
    d->capture = on;
}

// --- Injection ---------------------------------------------------------------------------------

namespace {

void pause(int ms)
{
    if (ms > 0)
        QThread::msleep(ms);
}

void tapKey(WORD vk, int delay)
{
    sendKey(vk, false);
    pause(delay);
    sendKey(vk, true);
    pause(delay);
}

void typeUnit(char16_t unit)
{
    INPUT in[2] = {};
    for (int i = 0; i < 2; ++i) {
        in[i].type = INPUT_KEYBOARD;
        in[i].ki.wScan = unit;
        in[i].ki.dwFlags = KEYEVENTF_UNICODE | (i ? KEYEVENTF_KEYUP : 0);
        in[i].ki.dwExtraInfo = kOwnEvent;
    }
    SendInput(2, in, sizeof(INPUT));
}

void typeText(const QString& text, const Settings& s)
{
    int sent = 0;
    for (QChar c : text) {
        if (c == QLatin1Char('\r'))
            continue;
        if (c == QLatin1Char('\n'))
            tapKey(VK_RETURN, s.keyDelay);
        else if (c == QLatin1Char('\t'))
            tapKey(VK_TAB, s.keyDelay);
        else
            typeUnit(c.unicode());
        pause(s.keyDelay);
        if (++sent % 20 == 0)
            pause(qMax(1, s.injectDelay));
    }
}

void waitForModifiers()
{
    for (int i = 0; i < 100; ++i) {
        if (!currentMods())
            return;
        QThread::msleep(10);
    }
}

// The clipboard needs a window of this thread as its owner.
HWND clipboardOwner()
{
    thread_local HWND hwnd = CreateWindowExW(0, L"STATIC", L"Typix", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr,
                                             GetModuleHandleW(nullptr), nullptr);
    return hwnd;
}

bool openClipboard()
{
    for (int i = 0; i < 20; ++i) {
        if (OpenClipboard(clipboardOwner()))
            return true;
        QThread::msleep(10);  // another program holds it for a moment
    }
    return false;
}

HGLOBAL globalCopy(const void* data, size_t size)
{
    HGLOBAL h = GlobalAlloc(GMEM_MOVEABLE, size ? size : 1);
    if (!h)
        return nullptr;
    void* p = GlobalLock(h);
    if (size)
        memcpy(p, data, size);
    else
        *static_cast<char*>(p) = 0;
    GlobalUnlock(h);
    return h;
}

struct SavedFormat {
    UINT format;
    QByteArray data;
};

// Every clipboard format that is plain memory; pictures held as GDI objects also exist as DIB.
std::vector<SavedFormat> saveClipboard()
{
    std::vector<SavedFormat> saved;
    if (!openClipboard())
        return saved;
    UINT format = 0;
    while ((format = EnumClipboardFormats(format)) != 0) {
        switch (format) {
        case CF_BITMAP: case CF_METAFILEPICT: case CF_PALETTE: case CF_ENHMETAFILE:
        case CF_OWNERDISPLAY: case CF_DSPBITMAP: case CF_DSPMETAFILEPICT: case CF_DSPENHMETAFILE:
            continue;
        default:
            break;
        }
        HANDLE h = GetClipboardData(format);
        if (!h)
            continue;
        const SIZE_T size = GlobalSize(h);
        const void* p = GlobalLock(h);
        if (!p)
            continue;
        saved.push_back({format, QByteArray(static_cast<const char*>(p), qsizetype(size))});
        GlobalUnlock(h);
    }
    CloseClipboard();
    return saved;
}

void restoreClipboard(const std::vector<SavedFormat>& saved)
{
    if (!openClipboard())
        return;
    EmptyClipboard();
    for (const SavedFormat& f : saved) {
        if (HGLOBAL h = globalCopy(f.data.constData(), size_t(f.data.size())))
            if (!SetClipboardData(f.format, h))
                GlobalFree(h);
    }
    CloseClipboard();
}

void setData(UINT format, const QByteArray& bytes)
{
    if (HGLOBAL h = globalCopy(bytes.constData(), size_t(bytes.size())))
        if (!SetClipboardData(format, h))
            GlobalFree(h);
}

// CF_HTML: the fragment with a header of byte offsets.
QByteArray htmlClipboard(const QString& html)
{
    const QByteArray before = "<html><body><!--StartFragment-->";
    const QByteArray after = "<!--EndFragment--></body></html>";
    const QByteArray fragment = html.toUtf8();
    const QByteArray headerTemplate =
        "Version:0.9\r\nStartHTML:0000000000\r\nEndHTML:0000000000\r\nStartFragment:0000000000\r\nEndFragment:0000000000\r\n";
    const int startHtml = int(headerTemplate.size());
    const int startFragment = startHtml + int(before.size());
    const int endFragment = startFragment + int(fragment.size());
    const int endHtml = endFragment + int(after.size());
    QByteArray header = QStringLiteral("Version:0.9\r\nStartHTML:%1\r\nEndHTML:%2\r\nStartFragment:%3\r\nEndFragment:%4\r\n")
                            .arg(startHtml, 10, 10, QLatin1Char('0'))
                            .arg(endHtml, 10, 10, QLatin1Char('0'))
                            .arg(startFragment, 10, 10, QLatin1Char('0'))
                            .arg(endFragment, 10, 10, QLatin1Char('0'))
                            .toLatin1();
    return header + before + fragment + after + QByteArray(1, '\0');
}

// CF_DIB: a bottom-up 32-bit bitmap.
QByteArray dib(const QImage& source)
{
    const QImage img = source.convertToFormat(QImage::Format_ARGB32);
    BITMAPINFOHEADER h = {};
    h.biSize = sizeof(h);
    h.biWidth = img.width();
    h.biHeight = img.height();
    h.biPlanes = 1;
    h.biBitCount = 32;
    h.biCompression = BI_RGB;
    h.biSizeImage = DWORD(img.width() * img.height() * 4);
    QByteArray out(reinterpret_cast<const char*>(&h), sizeof(h));
    for (int y = img.height() - 1; y >= 0; --y)
        out.append(reinterpret_cast<const char*>(img.constScanLine(y)), img.width() * 4);
    return out;
}

void pasteContent(const Injection& job)
{
    std::vector<SavedFormat> saved;
    if (job.settings.preserveClipboard)
        saved = saveClipboard();
    if (!openClipboard())
        return;
    EmptyClipboard();
    if (!job.imagePath.isEmpty()) {
        const QImage img(job.imagePath);
        if (!img.isNull())
            setData(CF_DIB, dib(img));
    } else {
        const std::wstring text = job.text.toStdWString();
        setData(CF_UNICODETEXT, QByteArray(reinterpret_cast<const char*>(text.c_str()),
                                           qsizetype((text.size() + 1) * sizeof(wchar_t))));
        if (!job.html.isEmpty())
            setData(RegisterClipboardFormatW(L"HTML Format"), htmlClipboard(job.html));
    }
    // Keep Typix's text out of the clipboard history (Win+V) and clipboard managers.
    const DWORD zero = 0;
    const QByteArray no(reinterpret_cast<const char*>(&zero), sizeof(zero));
    setData(RegisterClipboardFormatW(L"ExcludeClipboardContentFromMonitorProcessing"), QByteArray(1, '\0'));
    setData(RegisterClipboardFormatW(L"CanIncludeInClipboardHistory"), no);
    setData(RegisterClipboardFormatW(L"CanUploadToCloudClipboard"), no);
    CloseClipboard();
    const DWORD ours = GetClipboardSequenceNumber();

    Shortcut paste = parseShortcut(job.settings.pasteShortcut);
    if (paste.key < 0)
        paste = parseShortcut(QStringLiteral("CTRL+V"));
    const int delay = qMax(2, job.settings.keyDelay);
    const std::pair<unsigned, WORD> mods[] = {{ModCtrl, VK_CONTROL}, {ModAlt, VK_MENU}, {ModShift, VK_SHIFT}, {ModWin, VK_LWIN}};
    for (const auto& [bit, vk] : mods)
        if (paste.mods & bit)
            sendKey(vk, false);
    // Held as a person holds it: rich web editors clean up when the key goes up.
    sendKey(WORD(paste.key), false);
    pause(std::max(delay, job.settings.pasteKeyHold));
    sendKey(WORD(paste.key), true);
    pause(delay);
    for (const auto& [bit, vk] : mods)
        if (paste.mods & bit)
            sendKey(vk, true);
    for (int i = 0; i < job.cursorBack; ++i)
        tapKey(VK_LEFT, 1);

    if (job.settings.preserveClipboard) {
        QThread::msleep(qMax(50, job.settings.restoreClipboardDelay));
        if (GetClipboardSequenceNumber() == ours)
            restoreClipboard(saved);
    }
}

}  // namespace

void inject(const Injection& job)
{
    // Let the application receive the last key of the trigger before anything is removed.
    QThread::msleep(15);
    waitForModifiers();
    for (int i = 0; i < job.backspaces; ++i)
        tapKey(VK_BACK, std::max({1, job.settings.keyDelay, job.settings.backspaceDelay}));
    if (job.paste) {
        if (job.backspaces > 0)
            pause(job.settings.prePasteDelay);
        pasteContent(job);
        return;
    }
    typeText(job.text, job.settings);
    for (int i = 0; i < job.cursorBack; ++i)
        tapKey(VK_LEFT, 1);
}

// --- System ------------------------------------------------------------------------------------

bool accessibilityTrusted(bool)
{
    return true;  // Windows asks no permission for keyboard hooks
}

void openAccessibilitySettings() {}

bool canSendKeys()
{
    return true;
}

bool secureInputEnabled()
{
    return false;
}

AppInfo frontApp(bool withTitle)
{
    AppInfo info;
    const HWND hwnd = GetForegroundWindow();
    if (!hwnd)
        return info;
    wchar_t buffer[1024];
    if (GetClassNameW(hwnd, buffer, 1024))
        info.bundleId = QString::fromWCharArray(buffer);  // filter_class: the window class, as in Espanso
    if (withTitle) {
        const int len = GetWindowTextW(hwnd, buffer, 1024);
        info.title = QString::fromWCharArray(buffer, len);
    }
    DWORD pid = 0;
    GetWindowThreadProcessId(hwnd, &pid);
    if (HANDLE process = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) {
        DWORD size = 1024;
        if (QueryFullProcessImageNameW(process, 0, buffer, &size))
            info.exec = QString::fromWCharArray(buffer, int(size));
        CloseHandle(process);
    }
    return info;
}

qint64 frontTarget()
{
    return qint64(reinterpret_cast<quintptr>(GetForegroundWindow()));
}

// Windows lets only the program the person is using take the focus; attaching to its input
// queue for a moment makes the list count as part of it.
static void forceForeground(HWND hwnd)
{
    const HWND front = GetForegroundWindow();
    const DWORD frontThread = GetWindowThreadProcessId(front, nullptr);
    const DWORD ownThread = GetCurrentThreadId();
    const bool attach = front && frontThread != ownThread;
    if (attach)
        AttachThreadInput(frontThread, ownThread, TRUE);
    BringWindowToTop(hwnd);
    SetForegroundWindow(hwnd);
    SetFocus(hwnd);
    if (attach)
        AttachThreadInput(frontThread, ownThread, FALSE);
}

void activateSelf()
{
    for (QWindow* w : QGuiApplication::topLevelWindows()) {
        if (w->isVisible() && w->type() != Qt::Desktop)
            forceForeground(reinterpret_cast<HWND>(w->winId()));
    }
}

void activateTarget(qint64 target)
{
    const HWND hwnd = reinterpret_cast<HWND>(quintptr(target));
    if (hwnd && IsWindow(hwnd))
        forceForeground(hwnd);
}


// --- Launch at login: the Run key of the current user ------------------------------------------

namespace {
const char* kRunKey = "HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run";
}

bool launchAtLogin()
{
    return QSettings(QString::fromLatin1(kRunKey), QSettings::NativeFormat).contains(QStringLiteral("Typix"));
}

void setLaunchAtLogin(bool on)
{
    QSettings run(QString::fromLatin1(kRunKey), QSettings::NativeFormat);
    if (on)
        run.setValue(QStringLiteral("Typix"),
                     QStringLiteral("\"%1\"").arg(QDir::toNativeSeparators(QCoreApplication::applicationFilePath())));
    else
        run.remove(QStringLiteral("Typix"));
}

void openInEditor(const QString& path)
{
    // .yml usually has no program on Windows: Notepad then.
    const auto result = reinterpret_cast<INT_PTR>(
        ShellExecuteW(nullptr, L"open", reinterpret_cast<LPCWSTR>(QDir::toNativeSeparators(path).utf16()), nullptr,
                      nullptr, SW_SHOWNORMAL));
    if (result <= 32)
        QProcess::startDetached(QStringLiteral("notepad.exe"), {QDir::toNativeSeparators(path)});
}

}  // namespace typix::platform
