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

## Проверенная сборка на Debian 12

2026-11-08 собран `MDGUI-0.2.0-x86_64.AppImage` из коммита `382cd22`
на Debian 12 x86_64: GCC 12.2.0, Qt 6.4.2, glibc 2.36, libzip 1.7.3.
Исходники, внешний CMake-каталог, зависимости, инструменты и AppDir находились
в отдельном рабочем каталоге. Заголовки libzip и patchelf распакованы из пакетов
Debian в локальный префикс, системная установка не выполнялась. Для удалённой
компиляции пользователь отдельно разрешил четыре задания; упаковщик использовал
обычные настройки сценария. Локальный режим сборки на Atom остался однопоточным.

Проверены 95 ELF-файлов AppDir: максимальные требования — `GLIBC_2.35`
и `GLIBCXX_3.4.30`; отсутствующих библиотек и RPATH с путями сборочного хоста
не обнаружено. glibc и её загрузчик не включены. `libstdc++` также системная:
ей нужна поддержка `GLIBCXX_3.4.30`; одна версия glibc не описывает всю
совместимость. Включён `mmdr` 0.3.1, проверено создание SVG комплектным бинарником.

На Debian 12 прошли 174 выбранные проверки формул, изображений, рабочих сценариев
и исходного запуска; ещё 7 проверок выполнены для готового AppImage. Пройдены
обычный FUSE-запуск и запуск с `APPIMAGE_EXTRACT_AND_RUN=1`. На более новом хосте
с glibc 2.43 прошли 6 проверок запуска того же файла, включая открытие документа
и каталога с кириллицей/пробелами. Всё без ошибок и пропусков. Экспортные программы
на Debian 12 не устанавливались и в образ не включались; реальный экспорт на
этом хосте в данный прогон не входил. Графические сеансы X11/Wayland отдельно
не проверялись, автоматические GUI-проверки использовали offscreen.

Размер образа — 43 260 408 байт. SHA-256:

```text
3fa089e0f88ca02f4562ea696305526a30744825fad88d3acd71d67f27cf0b57
```

Локальный результат — `../mdgui-appimage-debian12-0.2.0-382cd22/`.
Рядом находятся `SHA256SUMS`, `BUILD-INFO.json` и `logs/abi-audit.json`;
исходники и инструменты сохранены в отдельном каталоге сборки Debian 12.
