# Turtle Code — v0.12.2

Нативный редактор кода для Linux и macOS на C++ и Qt Widgets. Для работы
с большими файлами используются буфер Piece Tree и отрисовка видимой области.

**[Скачать Turtle Code в GitHub Releases](https://github.com/Askay49/TurtleCode/releases)**

## Возможности

- **Git-панель на libgit2** (`Ctrl+Shift+G`) показывает статус и diff и поддерживает
  вложенные репозитории. Для записи в индекс, коммитов, смены веток и сетевых
  команд нужен `git` в `PATH`. [Руководство по Git](docs/GIT.md)
- **Редактор** с вкладками, разделением панелей, Vim-режимом, поддержкой
  `.editorconfig` и восстановлением несохранённых правок.
  `Ctrl+N` создаёт файл без имени, а первое сохранение через `Ctrl+S`
  предлагает выбрать имя и путь. Если открыт проект, диалог открывается в его корне.
- **Проекты** с деревом файлов, поиском и заменой по проекту. Поиск открывается
  по `Ctrl+Shift+F`.
- **Инструменты разработки** включают подсветку Tree-sitter, поддержку LSP,
  встроенный терминал и отладку через DAP.
- **Просмотр Markdown** для `.md` и `.markdown` по `Ctrl+Shift+V`. Цвета берутся из текущей темы.
- **Настройки** для тем, шрифтов и сочетаний клавиш. Интерфейс на русском и английском.

## Установка в Linux

В релизах доступны AppImage, `.deb` и архивы `.tar.gz` для x86_64 и ARM64.
Для Fedora есть `.rpm`, для Arch Linux — `.pkg.tar.zst`.

Для запуска AppImage на x86_64 сделайте файл исполняемым.

```sh
chmod +x Turtle_Code-x86_64.AppImage
./Turtle_Code-x86_64.AppImage
```

После сборки из исходников установить редактор для текущего пользователя можно
командой `cmake --install build --prefix "$HOME/.local"`. Бинарник будет доступен
по пути `~/.local/bin/turtle-code`.

## Сборки macOS

В релизах доступны `.dmg` и `.app.zip` для Apple Silicon и Intel.
Условия запуска и упаковка описаны в [инструкции по сборке](docs/BUILDING.md#пакеты-и-github-actions).

## Требования для сборки


- **CMake 3.25+**, компиляторы с поддержкой C++23 и C11, `pkg-config`.
- **Qt 6.2.4+** с модулями Core, Gui, Widgets, Network, Concurrent и Test.
- **EditorConfig Core C**, **SQLite 3** и **PCRE2** (8-битная версия 10.34+ и 16-битная) с заголовками.
- **Tree-sitter** с заголовками и API ограничения времени разбора или callback
  прогресса. Для сборки без Tree-sitter передайте CMake
  `-DTURTLE_CODE_ENABLE_TREE_SITTER=OFF`.
- **libgit2 1.1+** В Ubuntu и Debian пакет с заголовками называется `libgit2-dev`.

## Сборка и запуск

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build -j4
./build/turtle-code
```

Чтобы сразу открыть проект или файлы, передайте их пути в команду запуска.
Грамматики Tree-sitter устанавливаются в редакторе. Для LSP и DAP нужны отдельные
языковые серверы и адаптеры отладки.

Для сборки и запуска тестов используйте `cmake --build build --target turtle-code-check -j4`.

## Документация

- [Сборка, пакеты и тесты](docs/BUILDING.md) · [Большие проекты](docs/LARGE_PROJECTS.md) · [Архитектура](docs/ARCHITECTURE.md)
- [Подсветка](docs/HIGHLIGHTING.md) · [LSP](docs/LSP.md) · [Отладка](docs/DEBUGGING.md) · [Терминал](docs/TERMINAL.md)
- [Git](docs/GIT.md) · [Vim](docs/VIM.md) · [Сочетания клавиш](docs/SHORTCUTS.md) · [Темы](docs/THEMES.md)
- [EditorConfig](docs/EDITORCONFIG.md) · [Восстановление документов](docs/RECOVERY.md)

## Лицензия

Собственный код Turtle Code распространяется по [лицензии MIT](LICENSE).
Лицензии сторонних компонентов находятся рядом с ними в `third_party/`.
