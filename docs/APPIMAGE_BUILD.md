# Сборка AppImage

Для локального Linux x86_64 используется отдельный каталог `../mdgui-appimage/`.
Сценарий не устанавливает файлы в систему и не меняет её настройки. Компиляция
всегда идёт с `--parallel 1` из существующего `../mdgui-build/`.

## Инструменты

Скрипт сам загружает недостающие `linuxdeploy-x86_64.AppImage`,
`linuxdeploy-plugin-qt-x86_64.AppImage`, `appimagetool-x86_64.AppImage` и
`runtime-x86_64` в `../mdgui-appimage-tools/` из официальных выпусков
[linuxdeploy](https://github.com/linuxdeploy/linuxdeploy/releases),
[Qt-плагина](https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases),
[appimagetool](https://github.com/AppImage/appimagetool/releases) и
[runtime](https://github.com/AppImage/type2-runtime/releases).
Для каждого нового файла скрипт сверяет SHA-256 с полем `digest` в GitHub API и
записывает `SHA256SUMS`. Требуются `curl`, Python 3 и `sha256sum`; при отсутствии
сети перенесите инструменты и `SHA256SUMS` с другого хоста.
Для отдельной загрузки выполните `mdgui/tools/build-appimage.sh --fetch-tools`:
команда также скачает `mmdr` 0.3.1.
Путь инструментов задаётся через `MDGUI_APPIMAGE_TOOLS_DIR`.

## Команды

Из корня рабочего пространства:

```sh
cmake -S mdgui -B mdgui-build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON
mdgui/tools/build-appimage.sh
```

Перед сборкой установите CMake, компилятор C++20, libzip, Qt 6 с модулями Core,
Gui, Widgets, Svg, Xml, Test и программой `qmake6`. Если `qmake6` не находится в `PATH`,
укажите `QMAKE=/path/to/qmake6` перед командой сборки. Сценарий рассчитан на
Linux x86_64 и сам находит доступные плагины платформы Qt.

Скрипт всегда включает в AppImage `mmdr`: по умолчанию загружает закреплённый выпуск
[mermaid-rs-renderer v0.3.1](https://github.com/1jehuang/mermaid-rs-renderer/releases/tag/v0.3.1)
для x86_64 и сверяет SHA-256 архива. Для своего бинарника задайте
`MDGUI_MERMAID_EXECUTABLE=/absolute/path/to/mmdr` при запуске скрипта.
Вместе с обработчиком включается MIT-лицензия; перед упаковкой строится пробная
схема. Скрипт
устанавливает программу, значки SVG/PNG и ярлык в `AppDir`, затем `linuxdeploy` собирает
зависимости и Qt-плагины для X11, Wayland и offscreen. `appimagetool` упаковывает
образ с одним процессором SquashFS. Готовый файл появляется в
`../mdgui-appimage/` под именем `MDGUI-<версия>-x86_64.AppImage`;
номер берётся из `VERSION`. Для повторной сборки укажите **новый** каталог через
`MDGUI_APPIMAGE_OUTPUT_DIR`; существующие результаты скрипт сохраняет.

На этом хосте 2026-11-05 образ собран в `../mdgui-appimage-final/`.
Контрольные суммы локальных инструментов записаны в
`../mdgui-appimage-tools/SHA256SUMS`; итоговый образ проверяется отдельно через
`sha256sum ../mdgui-appimage-final/MDGUI-x86_64.AppImage`.

Для проверки раскладки без инструментов упаковки:

```sh
mdgui/tools/build-appimage.sh --prepare-only
MDGUI_TEST_BINARY="$PWD/mdgui-appimage/AppDir/AppRun" \
  MDGUI_TEST_PREFIX="$PWD/mdgui-appimage/AppDir/usr" \
  ./mdgui-build/mdgui_launch_tests
```

После упаковки проверьте запуск готового `.AppImage` с `--help` и `--version`,
открытие Markdown-файла и каталога, SVG-значок, темы и работу Mermaid. В среде
без FUSE можно запустить с `APPIMAGE_EXTRACT_AND_RUN=1`.

Pandoc, TeX/Typst и другие внешние программы экспорта в образ не включены;
экспорт использует их системную установку. Сборка на текущем хосте с Qt 6.11
и его glibc не доказывает совместимость со старыми дистрибутивами. Для выпуска
нужны испытания на целевых системах и аудит лицензий зависимостей.
