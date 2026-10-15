# Экспериментальная сборка Windows x64

Кросс-сборка выполняется на Linux без изменения `/opt/qt`, `/usr`,
системного PATH, настроек компилятора или пользовательских профилей.
Все команды выполняются из корня рабочего пространства. Компиляция — **одним заданием**.
Linux-сборка `mdgui-build/` не используется для Windows-артефактов.

## Комплект и отдельные каталоги

- Windows Qt: `/opt/qt/6.9.3/mingw_64`, модули Core/Gui/Widgets/Svg/Xml.
- Компилятор: `x86_64-w64-mingw32-g++-posix`, GCC 16. Системные alternatives не меняются.
- `mdgui-build-win64/host-qt/`: Linux-инструменты **той же Qt 6.9.3**, с локальной ICU 73.
- `mdgui-build-win64/deps/`: статические Windows zlib 1.3.2 и libzip 1.12.
- `mdgui-build-win64/app/`: объектные файлы и `mdgui.exe`.
- `mdgui-build-win64/portable/`: отдельный переносимый каталог, не место хранения исходников.

Системные moc/rcc Qt 6.11 не подходят для этого комплекта. Linux-инструменты 6.9.3
и ICU получены из официального репозитория Qt (пакет `qt.qt6.693.linux_gcc_64`).
Репозиторий имеет вложенный путь `qt6_693/qt6_693/`; версия пакета
`6.9.3-0-202509261207`. Использованы архивы `qtbase-Linux-RHEL_8_10-GCC-Linux-RHEL_8_10-X86_64.7z`
и `icu-linux-Rhel8.6-x86_64.7z` с этим префиксом версии. Контрольные суммы Qt
сверены с соседними файлами `.sha1` на зеркале репозитория.
Из архива ICU файлы нужно распаковать именно в `host-qt/lib/`.
`LD_LIBRARY_PATH` ниже задан только для отдельной команды, не глобально.

## Зависимости

Исходники: [zlib](https://zlib.net/) и [libzip](https://libzip.org/download/).
Каталоги исходников зависимостей также остаются под `mdgui-build-win64/`.
Для обеих библиотек используется `mdgui/cmake/toolchains/mingw64.cmake`.

zlib собирается с `ZLIB_BUILD_SHARED=OFF`, `ZLIB_BUILD_STATIC=ON`,
`ZLIB_BUILD_TESTING=OFF` и локальным `CMAKE_INSTALL_PREFIX=.../deps`.
libzip — с `BUILD_SHARED_LIBS=OFF`; инструменты, примеры, документация,
регрессии, GnuTLS/OpenSSL, BZip2/LZMA/Zstd выключены; Windows Crypto включена.
Каждая библиотека собирается через `cmake --build ... --parallel 1`,
затем устанавливается `cmake --install ...` **только в локальный префикс deps**.
В libzip и приложении явно заданы `ZLIB_INCLUDE_DIR=.../deps/include` и
`ZLIB_LIBRARY=.../deps/lib/libzs.a`, поскольку это имя статической zlib 1.3.2.
Linux pkg-config используется только Linux-сборкой, не кросс-сборкой.

## Повторная сборка приложения

После подготовки этих локальных зависимостей:

```sh
cmake -S mdgui -B mdgui-build-win64/app \
  -DCMAKE_TOOLCHAIN_FILE="$PWD/mdgui/cmake/toolchains/mingw64.cmake" \
  -DMDGUI_WINDOWS_QT_ROOT=/opt/qt/6.9.3/mingw_64 \
  -DMDGUI_WINDOWS_DEPS_ROOT="$PWD/mdgui-build-win64/deps" \
  -DCMAKE_PREFIX_PATH="/opt/qt/6.9.3/mingw_64;$PWD/mdgui-build-win64/deps" \
  -DQT_HOST_PATH="$PWD/mdgui-build-win64/host-qt" \
  -DZLIB_LIBRARY="$PWD/mdgui-build-win64/deps/lib/libzs.a" \
  -DZLIB_INCLUDE_DIR="$PWD/mdgui-build-win64/deps/include" \
  -DCMAKE_BUILD_TYPE=Release -DBUILD_TESTING=OFF
env LD_LIBRARY_PATH="$PWD/mdgui-build-win64/host-qt/lib" \
  cmake --build mdgui-build-win64/app --parallel 1
```

## Переносимый каталог

```sh
cmake -DBINARY="$PWD/mdgui-build-win64/app/mdgui.exe" \
  -DQT_ROOT=/opt/qt/6.9.3/mingw_64 \
  -DOUTPUT_DIR="$PWD/mdgui-build-win64/portable" \
  -DLICENSE_DIR="$PWD/mdgui-build-win64/licenses" \
  -P mdgui/cmake/BundleWindows.cmake
```

Выходной каталог должен быть пустым: скрипт отказывается заменять существующие
файлы. Для повторного запуска выбирайте новый каталог. Он копирует Qt-плагин
`qwindows`, изображения и стиль Windows, находит замыкание PE-импортов и отдаёт
приоритет MinGW runtime текущего компилятора, а не старым DLL из SDK Qt.
Системные DLL Windows не копируются. Формируются `qt.conf`, русский перевод,
`PE-IMPORTS.txt` и `SHA256SUMS`. Windows-EXE и `windeployqt.exe` не запускаются.

## Ограничения и ручная проверка

Pandoc, XeLaTeX/Typst и `mmdr.exe` не входят в комплект. См. `README.txt` внутри
переносимого каталога. PDF-шрифты нужно выбирать из установленных на Windows.
Идентификаторы файлов читаются Windows API, junction не обходятся;
дерево конвертера управляется Windows Job Object, без Unix-сигналов.

На хосте нет Wine. Успешная компиляция и проверка DLL **не означают проверенный
запуск на Windows**. На Windows требуется проверить открытие и сохранение
кириллических путей, layout и переименования, темы в уже открытом окне, все форматы
экспорта, отмену конвертации вместе с PDF-движком и сохранность прежнего результата.
Перед публичным распространением остаются аудит лицензий и проверка чистой системы.

## Результат проверки 2026-10-15

Release EXE собран, формат — PE x64 / Windows GUI. Переносимый каталог содержит
8 runtime DLL и 6 плагинов Qt, перевод и файлы лицензий. Внутренние 25 SHA256-сумм
и CRC ZIP проверены; отказ от замены непустого каталога также проверен.
Архив: `../mdgui-build-win64/MDGUI-Windows-x64.zip`.

Linux-модули пересобраны строго последовательно; пройдены 4 связанных набора
CTest: **163 passed, 0 failed, 0 skipped / 242,64 с**. Это редактор (33), каталоги
(21), запуск (7) и экспорт (102). Полный CTest в этой задаче не повторялся.
Журналы — `../mdgui-build-win64/`; реальный запуск Windows остаётся открытым.

После добавления статистики и «О программе» выполнена отдельная пересборка.
Новый каталог — `../mdgui-build-win64/portable-document-info/`, архив —
`../mdgui-build-win64/MDGUI-Windows-x64-document-info.zip`; прежний архив сохранён.
Проверены PE-импорты, 25 SHA256-сумм, совпадение EXE и CRC ZIP. Linux GUI-регрессия —
13 наборов / 258 passed, 0 failed, 0 skipped / 80,71 с. Журналы новой проверки —
`../mdgui-build/document-info-check/`. Windows-запуск по-прежнему не проверялся.
