MDGUI — экспериментальная Windows x64 сборка

Распакуйте весь архив в отдельный каталог и запустите mdgui.exe.
Не переносите EXE отдельно от DLL, qt.conf и каталога plugins.
Установка Qt, изменение реестра, системного PATH или настроек Linux не нужны.

Редактор использует Qt Widgets, без браузерного движка.
Настройки интерфейса сохраняются стандартным механизмом QSettings Windows.
Системный заголовок окна не переоформляется приложением.

Внешние зависимости экспорта в этот архив не включены:
- Pandoc для экспорта в PDF, ODT, HTML, EPUB и FB2.
- XeLaTeX или Typst для PDF (параметры оформления полнее поддержаны XeLaTeX).
- mmdr.exe (mermaid-rs-renderer) для Mermaid. Его можно положить рядом с mdgui.exe
  либо задать путь через MDGUI_MERMAID_RENDERER.
Pandoc и PDF-движок должны быть доступны через PATH запускаемого приложения.
Для PDF выберите установленные в Windows шрифты: стандартные DejaVu могут отсутствовать.
Ошибка или отсутствие внешнего инструмента выводятся в интерфейсе.

Кросс-компиляция и проверка DLL не заменяют запуск на Windows.
Эта сборка требует проверки открытия/сохранения файлов с кириллицей,
тем, дерева каталогов, пяти форматов экспорта и отмены PDF-конвертации.
Описание сборки находится в docs/WINDOWS_BUILD.md в исходном репозитории.

Исходники и сведения о сторонних компонентах:
https://gitflic.ru/project/egbobryshev/mdgui
https://download.qt.io/archive/qt/6.9/6.9.3/submodules/qtbase-everywhere-src-6.9.3.tar.xz
https://download.qt.io/archive/qt/6.9/6.9.3/submodules/qtsvg-everywhere-src-6.9.3.tar.xz
https://libzip.org/download/
https://zlib.net/
https://gcc.gnu.org/onlinedocs/libstdc++/manual/license.html

Перед публичным распространением необходим отдельный аудит лицензий и комплектности.
