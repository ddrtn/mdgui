# MDGUI

Настольный Markdown-редактор на C++20 и Qt 6 Widgets без встроенного
веб-движка. Основная платформа — Linux; предусмотрена сборка Windows x64.

Текущий выпуск — **0.2.0**. Версия доступна в меню **Помощь → О программе**
и через `mdgui --version`. История изменений — в [CHANGELOG.md](CHANGELOG.md),
порядок подготовки выпусков — в [руководстве](docs/RELEASING.md).

## Возможности

- Редактирование с подсветкой Markdown и панелью форматирования.
- Три режима документа: редактор, превью, редактор и превью рядом.
- В двухпанельном режиме порядок меняется через «Вид → Превью слева»,
  кнопку со стрелками или `Ctrl+Alt+4`. Выбранный порядок сохраняется.
- Рабочие каталоги с деревом Markdown-файлов и ручным порядком файлов
  и папок. Порядок автоматически сохраняется в `.mdgui/layout.json`.
- Превью таблиц с границами, подсветка кода, диаграммы Mermaid и формулы
  TeX-math через нативный движок MicroTeX.
- Экспорт в PDF, ODT, HTML, EPUB и FB2; настройки шрифтов, страницы
  и абзацев. Стандартный формат страницы — A4 книжная.
- Поиск, undo/redo, последние документы, статистика и темы интерфейса.
- Сохранение UTF-8, BOM и окончаний строк; проверка внешних изменений
  и предупреждение о несохранённом документе.

Набор математических команд ограничен. Все 44 формулы контрольной лекции
о реляционной алгебре проверены в превью и пяти форматах экспорта.
Размер математики в превью согласован с видимой высотой букв текста;
нижние индексы отделяются от следующих символов и при экспорте.
Для текстовых индексов проверяются рост ширины строки и отсутствие
пересечения с последующей скобкой по фактическим пикселям изображения.
Чтение шрифтовых метрик не зависит от числовой локали, включая `ru_RU`.
Поддержанный синтаксис и ограничения описаны в [документации формул](docs/MATH.md).

## Зависимости

### Для сборки

| Компонент | Требование |
| --- | --- |
| Компилятор | Поддержка C++20 |
| CMake | 3.22 или новее |
| Qt | 6.4 или новее: Core, Gui, Widgets, Svg, Xml |
| Qt Test | Для сборки и запуска тестов |
| libzip | 1.6 или новее |
| pkg-config | Для поиска libzip на Linux |

На Debian/Ubuntu зависимости устанавливаются командой:

```sh
sudo apt install build-essential cmake pkg-config libzip-dev \
    qt6-base-dev qt6-svg-dev
```

Доступность нужной версии Qt зависит от выпуска дистрибутива.
MicroTeX и tinyxml2 включены в исходники с закреплёнными ревизиями;
дополнительные системные пакеты для них не требуются. Шрифты формул
встроены в ресурсы приложения. Подробнее — [подключение MicroTeX](docs/MICROTEX.md).
Для работы в Wayland может потребоваться пакет `qt6-wayland`;
переводы стандартных диалогов предоставляет `qt6-translations-l10n`.

### Для дополнительных возможностей

| Инструмент | Назначение |
| --- | --- |
| `mmdr` / mermaid-rs-renderer | Mermaid в превью и экспорте |
| Pandoc | Экспорт во все поддерживаемые форматы |
| XeLaTeX или Typst | Формирование PDF через Pandoc |
| Установленные шрифты | Отображение текста и экспорт |

Редактирование и обычное превью не требуют Pandoc или TeX.
Для PDF расширенные настройки оформления полнее поддерживаются XeLaTeX.

Pandoc и PDF-движок должны находиться в `PATH`. Обработчик Mermaid
ищется рядом с приложением, в каталоге установки и в `PATH`;
явный путь задаётся переменной `MDGUI_MERMAID_RENDERER`.
Проверенные версии внешних инструментов — Pandoc 3.11 и `mmdr` 0.3.1.

## Сборка Linux

Все команды ниже выполняются из корня репозитория — каталога `mdgui/`.
Результаты сборки размещаются рядом с исходниками.

На текущем хосте Intel Atom сборка и тесты всегда выполняются
строго с одним заданием.

```sh
cmake -S . -B ../mdgui-build \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=ON

cmake --build ../mdgui-build --parallel 1
ctest --test-dir ../mdgui-build --parallel 1 --output-on-failure
../mdgui-build/mdgui
```

Для Debug-сборки доступны пресеты, уже ограниченные одним заданием:

```sh
cmake --preset atom-debug
cmake --build --preset atom-debug
ctest --preset atom-debug
```

GUI-тесты используют платформу offscreen. Для обычного запуска нужна
графическая сессия. При запуске можно передать файл или рабочий каталог:

```sh
../mdgui-build/mdgui /path/to/document.md
../mdgui-build/mdgui /path/to/notes
```

### Установка в отдельный каталог

```sh
cmake --install ../mdgui-build --prefix "$PWD/../mdgui-install"
../mdgui-install/bin/mdgui
```

Чтобы включить `mmdr` в установку и пакет, перед сборкой дополнительно
задайте CMake-параметр:

```sh
cmake -S . -B ../mdgui-build \
    -DMDGUI_MERMAID_EXECUTABLE=/absolute/path/to/mmdr
```

### Debian-пакет

Дополнительно требуется пакет `dpkg-dev`.

```sh
cmake --build ../mdgui-build --target package --parallel 1
```

Файл `.deb` появится в `../mdgui-build/`. Пакет использует системные
библиотеки Qt и libzip; совместимость зависит от системы сборки.
Pandoc и PDF-движок устанавливаются отдельно.

### AppImage x86_64

После настройки Release-сборки выполните:

```sh
tools/build-appimage.sh
```

Скрипт собирает приложение одним заданием, включает `mmdr`,
упаковывает зависимости Qt и создаёт образ в `../mdgui-appimage/`.
Недостающие инструменты упаковки загружаются автоматически
с проверкой SHA-256.

Дополнительно нужны `curl`, Python 3, `sha256sum` и `qmake6`.
Для повторной сборки используйте новый выходной каталог:

```sh
MDGUI_APPIMAGE_OUTPUT_DIR="$PWD/../mdgui-appimage-new" \
    tools/build-appimage.sh
```

Pandoc и PDF-движок в образ не включаются. Совместимость со старыми
дистрибутивами требует проверки на целевой системе.
Подробности: [сборка AppImage](docs/APPIMAGE_BUILD.md).

## Сборка Windows x64

Текущий комплект Qt 6.9.3 рассчитан на **Windows 10 версии 1809
(сборка 17763) или новее, либо Windows 11**. Windows 10 сборки 10240
не поддерживается. Проект остаётся на Qt 6.

Подготовленный процесс — кросс-сборка из Linux. Используются:

- Windows Qt 6.9.3 MinGW из `/opt/qt/6.9.3/mingw_64`.
- Кросс-компилятор `x86_64-w64-mingw32-g++-posix` и `windres`.
- Linux-инструменты Qt той же версии в `../mdgui-build-win64/host-qt/`.
- Windows-библиотеки zlib и libzip в `../mdgui-build-win64/deps/`.

Подготовка зависимостей описана в
[руководстве Windows](docs/WINDOWS_BUILD.md). После неё:

```sh
cmake -S . -B ../mdgui-build-win64/app \
    -DCMAKE_TOOLCHAIN_FILE="$PWD/cmake/toolchains/mingw64.cmake" \
    -DMDGUI_WINDOWS_QT_ROOT=/opt/qt/6.9.3/mingw_64 \
    -DMDGUI_WINDOWS_DEPS_ROOT="$PWD/../mdgui-build-win64/deps" \
    -DCMAKE_PREFIX_PATH="/opt/qt/6.9.3/mingw_64;$PWD/../mdgui-build-win64/deps" \
    -DQT_HOST_PATH="$PWD/../mdgui-build-win64/host-qt" \
    -DZLIB_LIBRARY="$PWD/../mdgui-build-win64/deps/lib/libzs.a" \
    -DZLIB_INCLUDE_DIR="$PWD/../mdgui-build-win64/deps/include" \
    -DCMAKE_BUILD_TYPE=Release \
    -DBUILD_TESTING=OFF

env LD_LIBRARY_PATH="$PWD/../mdgui-build-win64/host-qt/lib" \
    cmake --build ../mdgui-build-win64/app --parallel 1
```

### Переносимый комплект и установщик

Подготовьте переносимый каталог с Qt DLL, плагинами и `mmdr.exe`:

```sh
cmake -DBINARY="$PWD/../mdgui-build-win64/app/mdgui.exe" \
    -DQT_ROOT=/opt/qt/6.9.3/mingw_64 \
    -DOUTPUT_DIR="$PWD/../mdgui-build-win64/portable-new" \
    -DLICENSE_DIR="$PWD/../mdgui-build-win64/licenses" \
    -DMMDR_BINARY="$PWD/../mdgui-build-win64/mmdr.exe" \
    -P cmake/BundleWindows.cmake
```

Для установщика EXE требуются Python 3.9+ и NSIS 3 с доступным `makensis`:

```sh
python3 tools/build-windows-installer.py \
    --bundle ../mdgui-build-win64/portable-new \
    --output ../mdgui-build-win64/MDGUI-Setup.exe
```

Выходные пути должны быть новыми: сценарии сохраняют существующие
результаты. Установщик работает для текущего пользователя, создаёт
ярлыки и поддерживает удаление приложения.

Включённому `mmdr.exe` требуется Microsoft Visual C++ Redistributable x64.
Установщик предлагает официальную загрузку при отсутствии runtime.
Pandoc и PDF-движок устанавливаются отдельно.

Windows-поставка проверена на уровне сборки, импортов DLL и содержимого
архивов. Работа приложения на целевой Windows требует отдельной проверки.

## Документация

- [План разработки](DEVELOPMENT_PLAN.md)
- [Правила разработки](AGENTS.md)
- [Сборка Windows](docs/WINDOWS_BUILD.md)
- [Сборка AppImage](docs/APPIMAGE_BUILD.md)
- [Формулы и ограничения синтаксиса](docs/MATH.md)
- [Подключение MicroTeX и ресурсы](docs/MICROTEX.md)
- [Обработка превью](docs/PREVIEW_PIPELINE.md)
- [Проверки перед выпуском](docs/RELEASE_CHECKLIST.md)
- [Версии и подготовка выпуска](docs/RELEASING.md)
