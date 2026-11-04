# Typix

Замена текста по триггерам для macOS и Windows, как Espanso, но с **глобальными переменными**:
значение пишется один раз в `globals.yml` и подставляется во все шаблоны через `{{имя}}`.

## Конфиг

macOS: `~/Library/Application Support/Typix/`, Windows: `%APPDATA%\Typix\` — тот же формат, что у Espanso:

| Файл | Что в нём |
|---|---|
| `globals.yml` | глобальные переменные: `version: "2.5.0 (100)"` → `{{version}}` в любом шаблоне |
| `match/*.yml` | шаблоны: `trigger`, `replace`, `vars`, `word`, `propagate_case`, `regex`, `force_mode`, `imports`, `global_vars` … |
| `config/default.yml` | настройки: `backend`, `clipboard_threshold`, `search_shortcut`, `toggle_key`, `undo_backspace` … |
| `config/<имя>.yml` | настройки для отдельных программ (`filter_class` — bundle id на macOS / класс окна на Windows, `filter_exec`, `filter_title`) |

Файлы перечитываются сами после сохранения. Ошибки видны в меню Typix.

Отличия от Espanso:
- `globals.yml`: простая запись `имя: значение`, переменные могут ссылаться друг на друга (`fio: "{{last_name}} {{first_name}}"`);
- `global_vars` из любого файла видны во всех файлах, а не только в своём;
- `form` пока не поддерживается (есть `choice`).

Переменные: `echo`, `date`, `shell`, `script`, `clipboard`, `random`, `choice`, `match`.
Курсор после вставки — `$|$`. Несколько шаблонов с одним триггером — список выбора.
Поиск по всем шаблонам — ⌥Space.

## Установка

- macOS: `Typix-<версия>.dmg` из релиза. При первом запуске macOS попросит «Универсальный доступ» для Typix — без него он не видит набранные триггеры.
- Windows: `Typix-<версия>-Setup.exe` (без прав администратора) или portable zip.

Пункт «Поддержать автора ☕» в меню Typix — по желанию, программа бесплатная.

## Сборка

```sh
./build.sh          # macOS: тесты, Typix.app в /Applications, dist/Typix-<версия>.dmg
```

Windows собирается в GitHub Actions (`.github/workflows/windows.yml`, MSYS2 + Qt 6 + Inno Setup).
Журнал работы: `~/Library/Logs/Typix.log` (macOS).

Проверка конфига без запуска:

```sh
/Applications/Typix.app/Contents/MacOS/Typix --check
/Applications/Typix.app/Contents/MacOS/Typix --render :sig
```

C++20, Qt 6, yaml-cpp (в `third_party/`).
