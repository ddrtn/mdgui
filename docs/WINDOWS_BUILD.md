# Экспериментальная сборка Windows x64

## Минимальная версия Windows

Комплект Qt 6.9 требует **Windows 10 x64 версии 1809 (сборка 17763) или новее**
либо Windows 11 x64. Установщик проверяет номер сборки перед копированием файлов.
Для переносимого ZIP проверьте его самостоятельно командой `winver`.
См. [официальные требования Qt 6.9](https://doc.qt.io/archives/qt-6.9/supported-platforms.html).

Если при запуске отсутствует `SystemParametersInfoForDpi`, это ошибка загрузки
системного API. Наши `Qt6Gui.dll`, `Qt6Widgets.dll` и `qwindows.dll` импортируют её
из `USER32.dll`. По [документации Microsoft](https://learn.microsoft.com/en-us/windows/win32/api/winuser/nf-winuser-systemparametersinfofordpi)
функция появилась в Windows 10 версии 1607. Такая ошибка согласуется с более
старой ОС, но для вывода требуется номер сборки и полное сообщение с DLL.
VC Redistributable не добавляет функции `USER32.dll`. На Windows 1809+ нужно
проверять фактически загруженные библиотеки, а не заменять их наугад.

Актуальная поставка:
`../mdgui-releases/0.2.0/MDGUI-0.2.0-Windows-x64-Setup.exe` и
`../mdgui-releases/0.2.0/MDGUI-0.2.0-Windows-x64.zip`.

Кросс-сборка выполняется на Linux без изменения `/opt/qt`, `/usr`,
системного PATH, настроек компилятора или пользовательских профилей.
Все команды выполняются из корня рабочего пространства. Компиляция — **одним заданием**.
Linux-сборка `mdgui-build/` не используется для Windows-артефактов.

## Комплект и отдельные каталоги

- Windows Qt: `/opt/qt/6.9.3/mingw_64`, модули Core/Gui/Widgets/Svg/Xml/PrintSupport.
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

## Иконка приложения

`assets/windows/mdgui.ico` получен из существующего `assets/icons/mdgui.svg`:
прозрачные PNG-кадры 16/24/32/48/64/128/256 px. Для повторной генерации на Linux
используется отдельный небольшой инструмент на обычном Linux Qt Gui/Svg:

```sh
cmake -S mdgui/tools/icon-generator -B mdgui-build/icon-generator -DCMAKE_BUILD_TYPE=Release
cmake --build mdgui-build/icon-generator --parallel 1
env QT_QPA_PLATFORM=offscreen mdgui-build/icon-generator/mdgui_icon_generator \
  mdgui/assets/icons/mdgui.svg mdgui/assets/windows/mdgui.ico
```

ICO хранится в репозитории: для обычной Windows-кросс-сборки генератор не нужен.
CMake включает RC только на Windows и создаёт `mdgui.rc` во внешнем каталоге
из `assets/windows/mdgui.rc.in`. `windres` встраивает RT_ICON и RT_GROUP_ICON;
первая группа используется Проводником. Qt получает ICO из
`assets/application.qrc` для окна/панели задач, без зависимости от Linux icon theme
или отдельного файла рядом с EXE. На Linux сохранён выбор системного значка,
со встроенным SVG как запасным вариантом.

Нативный `mdgui_icon_tests` проверяет кадры и, при заданном
`MDGUI_WINDOWS_EXE=/absolute/path/mdgui.exe`, читает PE-ресурсы без запуска EXE:
сравнивает семь PNG побайтно с ICO и проверяет группу значков. Реальное
отображение значка и кэш Проводника требуют проверки на Windows.

## Переносимый каталог

```sh
cmake -DBINARY="$PWD/mdgui-build-win64/app/mdgui.exe" \
  -DQT_ROOT=/opt/qt/6.9.3/mingw_64 \
  -DOUTPUT_DIR="$PWD/mdgui-build-win64/portable-0.2.0" \
  -DLICENSE_DIR="$PWD/mdgui-build-win64/licenses" \
  -DMMDR_BINARY="$PWD/mdgui-build-win64/mmdr.exe" \
  -P mdgui/cmake/BundleWindows.cmake
```

Выходной каталог должен быть пустым: скрипт отказывается заменять существующие
файлы. Для повторного запуска выбирайте новый каталог. Он копирует Qt-плагин
`qwindows`, изображения и стиль Windows, находит замыкание PE-импортов и отдаёт
приоритет MinGW runtime текущего компилятора, а не старым DLL из SDK Qt.
Системные DLL Windows не копируются. Формируются `qt.conf`, русский перевод,
`PE-IMPORTS.txt` и `SHA256SUMS`. С `MMDR_BINARY` в комплект копируются Windows x64
`mmdr.exe` версии 0.3.1 и его лицензия. Архив официального выпуска
`mmdr-x86_64-pc-windows-msvc.zip` имеет SHA-256
`11df20c6a2b22c6dad95a8f0176c5530d4dc9de36ef289653ee9fea13027b14c`;
перед сборкой распакуйте из него `mmdr.exe` в указанный путь. Скрипт проверяет
формат PE и импорты. Windows-EXE и `windeployqt.exe` не запускаются.

## Установщик EXE

Требуются Python 3.9+ и NSIS 3 с `makensis`. NSIS можно распаковать в отдельный каталог,
не устанавливая в систему. После проверки переносимого каталога:

```sh
python3 mdgui/tools/build-windows-installer.py \
  --bundle mdgui-build-win64/portable-0.2.0 \
  --output mdgui-releases/0.2.0/MDGUI-0.2.0-Windows-x64-Setup.exe
```

Для локально распакованного NSIS дополнительно укажите `--makensis` (путь к
исполняемому файлу) и `--nsis-dir` (путь к `share/nsis`). Скрипт сверяет все
файлы с `SHA256SUMS`, создаёт список удаления и отказывается заменять готовый
установщик. Номер версии берётся из `VERSION` внутри комплекта и записывается
в свойства EXE установщика. Установка выполняется для текущего пользователя в
`%LOCALAPPDATA%\Programs\MDGUI`, добавляет ярлыки и запись удаления; деинсталлятор
удаляет только файлы поставки. Отдельный переносимый ZIP можно собрать командой:

```sh
(cd mdgui-build-win64 && cmake -E tar cf ../mdgui-releases/0.2.0/MDGUI-0.2.0-Windows-x64.zip \
  --format=zip -- portable-0.2.0)
```

## Ограничения и ручная проверка

Pandoc и XeLaTeX/Typst не входят в комплект. PDF-шрифты нужно выбирать из
установленных на Windows. Вложенный `mmdr.exe` 0.3.1 требует `VCRUNTIME140.dll`:
для Mermaid установите [Microsoft Visual C++ Redistributable x64](https://aka.ms/vc14/vc_redist.x64.exe).
Установщик проверяет наличие runtime и предлагает открыть официальную ссылку;
сам runtime не распространяется в нашем архиве.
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

После добавления иконки пересобран весь изменённый код, включая формулы.
Каталог — `../mdgui-build-win64/portable-icon-math/`, архив —
`../mdgui-build-win64/MDGUI-Windows-x64-icon-math.zip`; прежние архивы сохранены.
Значок встроен в EXE и Qt-ресурсы окна. Проверены семь RT_ICON и группа ID 1,
побайтное совпадение кадров с ICO, PE-импорты, 25 SHA256-сумм и CRC ZIP.
Нативные проверки — **3 набора / 28 passed, 0 failed, 0 skipped / 5,97 с**,
включая HiDPI и запуск Linux; на старом EXE отрицательный контроль нашёл отсутствие
иконки. Журналы/контактный лист — `../mdgui-build-win64/icon-check/`.
Запуск и отображение значка на самой Windows остаются ручной проверкой.

## Результат проверки 2026-11-05

После очередных доработок собран актуальный Release EXE в
`../mdgui-build-win64/app/mdgui.exe` и переносимый каталог
`../mdgui-build-win64/portable-20261105/`. Архив —
`../mdgui-build-win64/MDGUI-Windows-x64-20261105.zip`; старые сохранены.
Однопоточная сборка прошла без предупреждений. Проверены PE x64 GUI,
замыкание импортов, 25 SHA-256-сумм, CRC ZIP и совпадение EXE с архивом.
Нативный тест значка: 12 успешных проверок, включая семь кадров и PE-ресурсы.
Реальный запуск Windows не проводился; `mmdr.exe` и инструменты экспорта
в комплект не входят.

### Поставка с Mermaid и установщиком

Собраны новый переносимый ZIP и установщик NSIS для текущего пользователя.
`mmdr.exe` 0.3.1 и его лицензия включены в оба артефакта. В переносимом каталоге
сверены все 27 записей SHA-256; ZIP прошёл проверку CRC. Установщик распакован
через 7-Zip: все 28 файлов поставки побайтно совпали, лицензия присутствует.
Запуск установщика и Mermaid на Windows остаётся ручной проверкой.

После сообщения об отсутствующей `SystemParametersInfoForDpi` уточнены требования
ОС и собран установщик `MDGUI-0.1.0-Windows-x64-1809-Setup.exe` с проверкой
build 17763 до установки. В новом ZIP и установщике сверены все 28 файлов,
27 записей SHA-256 и CRC ZIP. Это проверка упаковки; устранение ошибки запуска
на компьютере пользователя не подтверждено, ожидаются данные `winver` и названия
остальных процедур/DLL.
