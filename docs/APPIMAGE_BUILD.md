# Сборка AppImage

Для локального Linux x86_64 используется отдельный каталог `../mdgui-appimage/`.
Сценарий не устанавливает файлы в систему и не меняет её настройки. Компиляция
всегда идёт с `--parallel 1` из существующего `../mdgui-build/`.

## Инструменты

Нужны исполняемые файлы `linuxdeploy-x86_64.AppImage` и
`linuxdeploy-plugin-qt-x86_64.AppImage` в каталоге
`../mdgui-appimage-tools/`. Получите их из официальных выпусков
[linuxdeploy](https://github.com/linuxdeploy/linuxdeploy/releases) и
[Qt-плагина](https://github.com/linuxdeploy/linuxdeploy-plugin-qt/releases),
сверьте опубликованные контрольные суммы и разрешите запуск через `chmod +x`.
Путь можно переопределить переменной `MDGUI_APPIMAGE_TOOLS_DIR`.

## Команды

Из корня рабочего пространства:

```sh
cmake -S mdgui -B mdgui-build -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=ON \
  -DMDGUI_MERMAID_EXECUTABLE=/absolute/path/to/mmdr
mdgui/tools/build-appimage.sh
```

Если `mmdr` не нужен в комплекте, пропустите его параметр CMake. Скрипт
устанавливает программу, значок и ярлык в `AppDir`, затем `linuxdeploy` собирает
зависимости и Qt-плагины для X11, Wayland и offscreen. Готовый файл появляется в
`../mdgui-appimage/`. Для повторной сборки укажите **новый** каталог через
`MDGUI_APPIMAGE_OUTPUT_DIR`; существующие результаты скрипт сохраняет.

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
