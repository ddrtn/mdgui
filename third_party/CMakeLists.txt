# Pinned source snapshots; configuration and builds never download dependencies.
add_library(mdgui_tinyxml2 STATIC tinyxml2/tinyxml2.cpp)
target_include_directories(mdgui_tinyxml2 SYSTEM PUBLIC tinyxml2)
set_target_properties(mdgui_tinyxml2 PROPERTIES AUTOMOC OFF AUTORCC OFF)

file(GLOB_RECURSE microtex_sources CONFIGURE_DEPENDS
    microtex/src/atom/*.cpp microtex/src/box/*.cpp microtex/src/core/*.cpp
    microtex/src/fonts/*.cpp microtex/src/utils/*.cpp microtex/src/res/*.cpp)
add_library(mdgui_microtex STATIC ${microtex_sources}
    microtex/src/latex.cpp microtex/src/render.cpp
    microtex/src/platform/qt/graphic_qt.cpp microtex/microtex.qrc)
target_include_directories(mdgui_microtex SYSTEM PUBLIC microtex/src)
target_compile_definitions(mdgui_microtex PUBLIC BUILD_QT)
target_link_libraries(mdgui_microtex PUBLIC Qt6::Gui PRIVATE mdgui_tinyxml2)
set_target_properties(mdgui_microtex PROPERTIES AUTOMOC OFF)
if(MSVC)
    target_compile_options(mdgui_microtex PRIVATE /utf-8)
endif()

install(FILES microtex/LICENSE microtex/UPSTREAM.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/third-party/microtex)
install(DIRECTORY microtex/res/fonts/licences/
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/third-party/microtex/fonts)
install(FILES microtex/res/cyrillic/LICENSE
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/third-party/microtex/cyrillic)
install(FILES microtex/res/greek/LICENSE
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/third-party/microtex/greek)
install(FILES tinyxml2/LICENSE.txt tinyxml2/UPSTREAM.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/third-party/tinyxml2)
