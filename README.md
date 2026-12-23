<p align="center">
  <img src="docs/icon.png" width="140" alt="Typix">
</p>

<h1 align="center">Typix</h1>

<p align="center">
  <b>Замена текста по триггерам для macOS и Windows — как Espanso, но с глобальными переменными</b><br>
  набрали <code>:sig</code> — получили подпись · одно значение в <code>globals.yml</code> — во всех шаблонах сразу
</p>

<p align="center">
  <img src="https://img.shields.io/badge/macOS-13%2B-black?logo=apple" alt="macOS 13+">
  <img src="https://img.shields.io/badge/Windows-10%20%7C%2011-0078D4?logo=windows" alt="Windows 10 / 11">
  <img src="https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus" alt="C++20">
  <img src="https://img.shields.io/badge/Qt-6-41CD52?logo=qt" alt="Qt 6">
  <img src="https://img.shields.io/badge/%D0%BA%D0%BE%D0%BD%D1%84%D0%B8%D0%B3-YAML%20%D0%BA%D0%B0%D0%BA%20%D0%B2%20Espanso-CB171E?logo=yaml&logoColor=white" alt="Конфиг YAML как в Espanso">
  <a href="https://github.com/Bryal52/Typix/releases/latest"><img src="https://img.shields.io/badge/%D0%B2%D0%B5%D1%80%D1%81%D0%B8%D1%8F-1.0.0-14B8A6" alt="Версия 1.0.0"></a>
</p>

<p align="center">
  <a href="https://github.com/Bryal52/Typix/releases/latest/download/Typix-1.0.0.dmg"><img src="https://img.shields.io/badge/%D0%A1%D0%BA%D0%B0%D1%87%D0%B0%D1%82%D1%8C_%D0%B4%D0%BB%D1%8F_macOS-1.0.0-000000?style=for-the-badge&logo=apple&logoColor=white" alt="Скачать для macOS" height="36"></a>
  &nbsp;
  <a href="https://github.com/Bryal52/Typix/releases/latest/download/Typix-1.0.0-Setup.exe"><img src="https://img.shields.io/badge/%D0%A1%D0%BA%D0%B0%D1%87%D0%B0%D1%82%D1%8C_%D0%B4%D0%BB%D1%8F_Windows-1.0.0-0078D4?style=for-the-badge&logo=windows&logoColor=white" alt="Скачать для Windows" height="36"></a>
</p>

<p align="center">
  <a href="https://github.com/Bryal52/Typix/releases/latest/download/Typix-1.0.0-windows-x64-portable.zip">Windows без установки (zip)</a> ·
  <a href="#english">English</a>
</p>

<p align="center">
  <img src="docs/screenshots/search.png" width="640" alt="Поиск по шаблонам">
</p>

---

## ✨ О программе

Typix живёт в строке меню (на Windows — в трее) и следит за тем, что вы печатаете. Набрали триггер — например `:sig` — и он тут же превращается в нужный текст: подпись, адрес, шаблон баг-репорта, сегодняшнюю дату. Работает в любой программе: в браузере, мессенджере, Jira, почте, редакторе кода.

Формат конфига — тот же, что у Espanso, поэтому переезд занимает минуту. Но есть то, чего Espanso не умеет.

## 🌍 Глобальные переменные — главное отличие

В Espanso одно и то же значение (версия приложения, телефон, модель устройства) приходится вписывать в каждый шаблон. Вышла новая версия — правите весь файл и обязательно что-нибудь пропускаете.

В Typix значение пишется **один раз** в `globals.yml`:

```yaml
# globals.yml
version: "2.5.0 (100)"
device: "iPhone 16 Pro"
name: "Иван Петров"
signature: "{{name}}, QA"        # переменные могут ссылаться друг на друга

today:
  type: date
  params:
    format: "%d.%m.%Y"
```

…и подставляется во **все** шаблоны через `{{имя}}`:

```yaml
# match/base.yml
matches:
  - trigger: ":bug"
    replace: |
      Версия приложения: {{version}}
      Устройство: {{device}}
      Дата: {{today}}
      {{signature}}
```

Поменяли `version` и сохранили файл — Typix сам перечитал конфиг, и все шаблоны уже с новой версией.

## 🚀 Возможности

### ⌨️ Триггеры как в Espanso
`trigger` и `triggers`, `word` (срабатывает только целым словом), `propagate_case` (`:Sig` → «С уважением», `:SIG` → «С УВАЖЕНИЕМ»), регулярные выражения с именованными группами, `$|$` — где оставить курсор после вставки.

### 🧩 Один триггер — несколько вариантов
Несколько шаблонов с одинаковым триггером показывают аккуратный список: стрелками выбрали, Enter — вставили.

<p align="center">
  <img src="docs/screenshots/choice.png" width="560" alt="Выбор варианта для :bug">
</p>

### 🔎 Поиск по всем шаблонам — ⌥Space / Alt+Space
Забыли триггер — откройте поиск и найдите шаблон по тексту.

### 🧮 Переменные всех типов Espanso

| Тип | Что подставляет |
|---|---|
| `echo` | текст (в `globals.yml` достаточно `имя: значение`) |
| `date` | дату и время в любом формате, со сдвигом и языком |
| `shell` / `script` | вывод команды или скрипта |
| `clipboard` | содержимое буфера обмена |
| `random` | случайный вариант из списка |
| `choice` | вариант, выбранный в списке |
| `match` | результат другого шаблона |

### 📋 Бережно с буфером обмена
Короткие тексты печатаются, длинные вставляются через буфер обмена — а ваше содержимое буфера потом возвращается на место. На Windows вставленный текст ещё и не попадает в историю буфера (Win+V).

### ↩️ Backspace отменяет
Нажали Backspace сразу после замены — вернётся набранный триггер.

### 🔄 Конфиг перечитывается сам
Сохранили файл — изменения уже работают. Если в YAML ошибка, Typix покажет файл и строку в меню, а всё остальное продолжит работать.

### 🪟 Настройки под программы
`config/<имя>.yml` с `filter_class`, `filter_exec` или `filter_title` — свои настройки для отдельной программы, например вставка только через буфер в терминале.

## 🔒 Безопасность и приватность

Typix видит клавиатуру, поэтому он устроен так, чтобы им нельзя было воспользоваться как перехватчиком.

- **Обычный набор не запоминается.** Буквы, которые не могут быть частью триггера, отсеиваются прямо в перехватчике и до остальной программы не доходят. Typix начинает следить только с первого символа какого-нибудь триггера (например, `:`) и забывает набранное, как только триггер уже не может получиться. Память после этого затирается. Набранный текст не пишется ни в журнал, ни куда-либо ещё.
- **Нет сети.** В Typix нет сетевого кода, и сборка останавливается, если он появится. На macOS Typix при запуске ещё и просит систему запретить ему сеть: ядро отклоняет любые подключения и запросы имён самого Typix и всех команд `shell`/`script`, снять запрет до выхода нельзя. Командам также недоступны `open`, `osascript`, `shortcuts` и `launchctl`, через которые можно попросить другую программу. Если запрет не включился, команды не запускаются. На Windows такого запрета для программы нет.
- **Буфер обмена не уходит на другие устройства.** На macOS вставки Typix не передаются через общий буфер обмена Apple на iPhone, iPad и другие Mac, на Windows — в облачный буфер.
- **Команды только из ваших файлов.** Переменные `shell` и `script` запускаются, только если файл лежит в папке конфига, принадлежит вам и никто другой не может его менять. Из чужих пакетов (`match/packages/`) — только если в `config/default.yml` включено `allow_package_commands: true`.
- **Разрешение привязано к подписи.** Доступ к клавиатуре на macOS получает именно эта сборка Typix, а не любая программа с тем же именем. Hardened Runtime не даёт подгрузить в Typix чужой код через `DYLD_INSERT_LIBRARIES`.
- **Значения не становятся командами.** В `shell` переменные `{{имя}}` попадают в команду через окружение (`"$TYPIX_ИМЯ"`), а не текстом: содержимое буфера обмена или найденное регуляркой не может выполниться как команда. Текст ошибок команд в журнал не пишется.
- **Защита от «YAML-бомб».** Файл, в котором ссылки `&`/`*` разворачиваются в миллионы значений, отклоняется за доли секунды, а не съедает гигабайты памяти.
- **Клавиатура не может застрять.** Пока открыт список выбора, клавиши идут в него; если Typix завис, через несколько секунд клавиатура возвращается программам.
- **Папка конфига и журнал** закрыты от других пользователей компьютера.

## 📁 Где лежит конфиг

| | |
|---|---|
| macOS | `~/Library/Application Support/Typix/` |
| Windows | `%APPDATA%\Typix\` |

| Файл | Что в нём |
|---|---|
| `globals.yml` | глобальные переменные |
| `match/*.yml` | шаблоны (`matches`, `imports`, `global_vars`) |
| `config/default.yml` | настройки: `backend`, `clipboard_threshold`, `search_shortcut`, `toggle_key`, `undo_backspace` … |

Все пункты — в меню Typix: «Глобальные переменные…», «Шаблоны…», «Настройки…».

## 🔁 Переезд с Espanso

Скопируйте папки `config` и `match` из конфига Espanso в папку Typix — и всё заработает как было. Затем вынесите повторяющиеся значения в `globals.yml` и замените их в шаблонах на `{{имя}}`.

Отличия: `global_vars` из любого файла видны во **всех** файлах (в Espanso — только в своём), а `form` пока не поддерживается — вместо неё есть `choice`.

## 📥 Установка

**macOS** — откройте `Typix-1.0.0.dmg` и перетащите Typix в «Программы». При первом запуске macOS попросит доступ: *Системные настройки → Конфиденциальность и безопасность → Универсальный доступ → Typix*. Без него Typix не видит набранные триггеры. Перезапуск после выдачи доступа не нужен.

**Windows** — запустите `Typix-1.0.0-Setup.exe` (права администратора не нужны) или распакуйте portable zip.

Typix сам добавляется в автозапуск; выключить можно в меню — «Запускать при входе».

## 🛠 Сборка из исходников

```sh
./build.sh               # macOS: тесты, Typix.app в /Applications и dist/Typix-<версия>.dmg
./build.sh --no-install  # то же, но без установки
tools/make-signing-identity.sh   # один раз: своя подпись, чтобы доступ не сбрасывался после обновлений
```

Windows собирается в GitHub Actions: MSYS2, Qt 6, Inno Setup (`.github/workflows/windows.yml`).

Проверить конфиг без запуска:

```sh
Typix --check                  # ошибки и сколько шаблонов и переменных прочитано
Typix --render :sig            # что вставит триггер
```

C++20 · Qt 6 · yaml-cpp. Ядро (конфиг, триггеры, переменные) общее для обеих систем, отдельно только работа с клавиатурой.

## 🧪 Тесты

Больше 100 автоматических тестов, без клавиатуры и экрана: конфиг, переменные, даты, распознавание триггеров (сверка с предыдущей версией на сотнях тысяч случайных нажатий и замер скорости), безопасность команд, устойчивость к испорченному YAML, окно выбора. Они прогоняются в `build.sh` и в сборке для Windows, а также собираются с AddressSanitizer и UBSan:

```sh
cmake -S . -B build-asan -DTYPIX_SANITIZE=ON && cmake --build build-asan && ctest --test-dir build-asan
```

## ☕ Поддержать автора

<img src="resources/donate/kitten.png" width="120" align="right" alt="Котик">

Typix бесплатный и таким останется. Если хочется угостить автора кофе — в меню Typix есть пункт «Поддержать автора ☕». Спасибо!

<br clear="right">

---

<a id="english"></a>

## 🇬🇧 English

**Typix** is a text expander for macOS and Windows that reads Espanso's config format — plus **global variables**. Write a value once in `globals.yml` (`version: "2.5.0"`) and every snippet in every file gets it through `{{version}}`. Change it once, save, done: Typix reloads by itself.

- Espanso-style snippets: `trigger`/`triggers`, `word`, `propagate_case`, regex triggers, `$|$` cursor, `imports`, app-specific configs (`filter_class`, `filter_exec`, `filter_title`).
- All Espanso variable types: `echo`, `date`, `shell`, `script`, `clipboard`, `random`, `choice`, `match`. Globals may refer to each other.
- Several snippets with one trigger open a small picker; Alt+Space searches all snippets.
- Long texts are pasted through the clipboard, and your clipboard is restored afterwards; Backspace right after an expansion brings the trigger back.
- Config: `~/Library/Application Support/Typix` on macOS, `%APPDATA%\Typix` on Windows. Menu and messages in Russian and English.
- macOS needs the Accessibility permission (System Settings → Privacy & Security → Accessibility → Typix).

Built with C++20, Qt 6 and yaml-cpp. Donations are completely optional — Typix is free and always will be.
