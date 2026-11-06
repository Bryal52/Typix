# Typix — план и решения

Начат 2026-11-04 как замена Espanso: главное — глобальные переменные (`globals.yml`).

## Решено
- C++20 / Qt 6, иконка только в строке меню (LSUIElement), bundle id `com.umid.typix`.
- Формат конфига и логика — как у Espanso (config/, match/, vars, imports, word, propagate_case,
  regex, force_mode, backend auto/clipboard/inject, clipboard_threshold, undo_backspace, search ⌥Space,
  toggle_key, app-specific configs). Конфиг: `~/Library/Application Support/Typix`.
- `core/` без интерфейса (конфиг, поиск триггеров, переменные) — для будущей версии под Windows.
- Тексты интерфейса — `resources/lang/{ru,en}.json`.
- Логотип `{T}` рисуется кодом (`app/Logo.cpp`), бирюзовый.
- Автозапуск — LaunchAgent `~/Library/LaunchAgents/com.umid.typix.plist` (включается при первом запуске).
- Подпись ad-hoc с требованием `identifier "com.umid.typix"`, чтобы «Универсальный доступ» не слетал после пересборки.
- Конфиг Espanso перенесён 2026-11-04 (повторы вынесены в globals.yml); Espanso и копия его конфига удалены.
- Опубликован 2026-11-04: github Bryal52/Typix, публичный, без лицензии (как Packix). Личный конфиг в репозиторий не попадает.
- Донат: пункт меню «Поддержать автора ☕» → окно с котиком (resources/donate/kitten.png, рисует tools/makekitten.cpp) и картами (donate.json).
- Windows: platform/windows/Platform_win.cpp (WH_KEYBOARD_LL, SendInput, буфер обмена Win32, автозапуск через HKCU Run), конфиг %APPDATA%\Typix, сборка — GitHub Actions + Inno Setup.

## Безопасность и скорость (2026-11-06)
- Matcher на хэш-таблицах: 0,2 мкс на клавишу при 1000 триггерах (было 12,6). Старая версия лежит в
  tests/reference и сверяется с новой на случайном наборе.
- Обычный набор не запоминается (только от первого символа триггера), память затирается.
- Режим записи нажатий в журнал удалён; журнал и папка конфига — только для владельца.
- shell/script — только из своих файлов (владелец, никто другой не пишет, не match/packages).
- Подпись: без требования «только идентификатор» (любое приложение с тем же id получило бы доступ);
  Hardened Runtime; своя подпись — tools/make-signing-identity.sh.
- Тесты: tst_core, tst_matcher, tst_security, tst_ui (offscreen); сборка с ASan/UBSan — TYPIX_SANITIZE.

## Потом
- form (формы с полями).
- Окно редактирования глобальных переменных.
