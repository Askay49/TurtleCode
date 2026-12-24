# Сборка и тесты

Все команды выполняются из корня Turtle Code. Сборка редактора и тесты разделены;
отдельный каталог для тестов не нужен.

## Редактор

Для поддержки EditorConfig установите EditorConfig Core C с заголовками
(`libeditorconfig-dev` в Ubuntu); общие зависимости перечислены в README.
В Linux сборка с заголовками Fontconfig (`libfontconfig-dev` в Ubuntu)
ускоряет выбор системного моноширинного шрифта при запуске.

```sh
cmake -S . -B build
cmake --build build -j4
./build/turtle-code
```

Обычная сборка не компилирует тестовые программы и не запускает CTest.
`BUILD_TESTING=ON` по умолчанию оставляет доступными отдельные тестовые цели.
`-DBUILD_TESTING=OFF` полностью отключает их регистрацию.
Прежний параметр `TURTLE_CODE_RUN_TESTS_AFTER_BUILD` удалён; старое значение
в CMakeCache очищается при настройке.

## Тесты

Собрать тесты без запуска:

```sh
cmake --build build --target turtle-code-tests -j4
```

Запустить уже собранные тесты:

```sh
ctest --test-dir build --output-on-failure -LE memory
```

Либо одной отдельной командой собрать тесты и затем запустить их:

```sh
cmake --build build --target turtle-code-check -j4
```

Полный набор включает оконные тесты: их собственная тестовая программа
компилирует код окна, но не зависит от сборки исполняемого файла редактора.
Можно собирать и запускать отдельный тест, например:

```sh
cmake --build build --target turtle-code-debug-tests -j4
ctest --test-dir build -R '^debug$' --output-on-failure
```

Тесты памяти по-прежнему включаются явно через `TURTLE_CODE_MEMORY_TESTS=ON`;
их запуск описан в `MEMORY_TESTS.md`. Реальные адаптеры отладки требуют
переменных окружения, перечисленных в `DEBUGGING.md`.

## Пресеты Ninja

Для отдельных конфигураций Debug и Release сохранены прежние каталоги
`build/debug` и `build/release`. Не меняйте генератор поверх существующего
`build` с Makefiles.

```sh
cmake --preset debug
cmake --build --preset debug -j4
cmake --build --preset debug-tests -j4
ctest --preset debug
```

Для Release доступны аналогичные пресеты `release` и `release-tests`.

## Пакеты и GitHub Actions

Workflow [Build packages](../.github/workflows/appimage.yml) запускается при push
в `main`, при push тега `v*` и для pull request. Для ручного запуска в GitHub
Actions выберите **Build packages**, затем **Run workflow**. Пакеты доступны
в разделе Artifacts успешного запуска в течение 30 дней. При отправке тега,
совпадающего с версией приложения, workflow публикует все пакеты и `SHA256SUMS`
в одном GitHub Release после прохождения проверок.

Чтобы повторить неудавшуюся сборку релиза после исправления workflow, запустите
**Build packages** вручную из ветки `main` и укажите существующий тег в поле
`release_tag`. Workflow возьмёт исходники из тега и опубликует пакеты после
прохождения проверок.

| Целевая система | Архитектура | Пакеты |
| --- | --- | --- |
| Ubuntu 22.04 и совместимые Linux | x86_64, ARM64 | `.AppImage`, `.tar.gz` |
| Ubuntu 22.04, 24.04, 26.04 и Debian 13 | amd64, arm64 | Один общий `.deb` на архитектуру |
| Fedora 44 | x86_64 | `.rpm` |
| Arch Linux | x86_64 | `.pkg.tar.zst` |
| macOS | Apple Silicon и Intel | `.dmg`, `.app.zip` |

В Linux-архивах `.tar.gz` лежит дерево установки. Для запуска бинарника из
архива нужны системные библиотеки. Сборки macOS содержат Qt и сторонние
библиотеки. Для Apple Silicon используется ad-hoc подпись. Developer ID
и нотарификация Apple в workflow отсутствуют.

Сборка macOS для Intel получает зависимости через MacPorts, сборка для Apple
Silicon через Homebrew.

### AppImage

После скачивания сделайте AppImage исполняемым, например
`chmod +x Turtle_Code-x86_64.AppImage`. Файл для ARM64 называется
`Turtle_Code-aarch64.AppImage`.

Сборки выполняются на Ubuntu 22.04 с GCC 12, Qt 6 и Tree-sitter.
Перед упаковкой запускается стандартный набор тестов CTest.
linuxdeploy с Qt-плагином упаковывает приложение и зависимости, включая
EditorConfig, платформенные плагины X11/Wayland и библиотеки TLS. Версии упаковщиков закреплены
тегами выпусков и SHA-256 в `packaging/build-appimage.sh`.
После упаковки проверяются наличие библиотеки EditorConfig в образе и запуск
AppImage с `--version` через Qt offscreen. Для тега версия должна совпасть с его именем.
Это не проверка реальной графической сессии или всех дистрибутивов.

Для локальной упаковки на Ubuntu 22.04 установите зависимости из workflow,
соберите Release с префиксом `/usr`, затем выполните:

```sh
bash packaging/build-appimage.sh build/appimage dist
chmod +x dist/Turtle_Code-x86_64.AppImage
./dist/Turtle_Code-x86_64.AppImage
```

Для запуска AppImage может потребоваться FUSE 2. Без FUSE можно запустить
`./dist/Turtle_Code-x86_64.AppImage --appimage-extract-and-run`.
Языковые серверы, отладочные адаптеры, Git CLI и инструменты сборки грамматик
по-прежнему устанавливаются отдельно. Файл AppImage не содержит весь toolchain.

### Универсальный DEB

Пакет создаётся из AppImage той же архитектуры. Он устанавливает Qt, плагины,
libgit2, Tree-sitter и EditorConfig в `/usr/lib/turtle-code`. Команда
`turtle-code`, ярлык и иконки доступны в стандартных системных каталогах.
GitHub Actions устанавливает один и тот же файл в чистые контейнеры четырёх
целевых систем и проверяет запуск через Qt offscreen.

Чтобы собрать `.deb` локально из уже готового AppImage и установить его на amd64:

```sh
bash packaging/build-deb.sh dist/Turtle_Code-x86_64.AppImage dist
sudo apt install ./dist/turtle-code_0.12.2-1_amd64.deb
```

## Установка

После сборки:

```sh
cmake --install build --prefix "$HOME/.local"
```

Программа устанавливается в `bin`, ярлык — в `share/applications`,
иконки SVG и PNG — в `share/icons/hicolor` относительно выбранного префикса.
Для `~/.local` права администратора не нужны. Проверьте, что `~/.local/bin`
входит в `PATH` графической сессии. Подробности обновления меню приведены
в [README](../README.md#установка-в-linux).

Для индекса и поиска нужны SQLite 3 и PCRE2-16 (`libsqlite3-dev`, `libpcre2-dev`).
Работа с большими проектами и нагрузочный сценарий описаны в [LARGE_PROJECTS.md](LARGE_PROJECTS.md).
