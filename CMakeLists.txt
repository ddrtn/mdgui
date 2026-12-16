cmake_minimum_required(VERSION 3.22)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/VERSION" mdgui_version)
string(STRIP "${mdgui_version}" mdgui_version)
if(NOT mdgui_version MATCHES "^(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)\\.(0|[1-9][0-9]*)$")
    message(FATAL_ERROR "VERSION must contain MAJOR.MINOR.PATCH")
endif()
project(mdgui VERSION ${mdgui_version} LANGUAGES CXX)
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS VERSION)
configure_file(src/app/version.h.in generated/mdgui_version.h @ONLY)
configure_file(VERSION release-version.txt COPYONLY)
set(MDGUI_SOURCE_ID "" CACHE STRING "Optional source identity for externally prepared source archives")
set(mdgui_identity_command "${CMAKE_COMMAND}" "-DSOURCE_DIR=${CMAKE_CURRENT_SOURCE_DIR}"
    "-DOUTPUT_DIR=${CMAKE_CURRENT_BINARY_DIR}" "-DSOURCE_ID=${MDGUI_SOURCE_ID}"
    -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/BuildIdentity.cmake")
execute_process(COMMAND ${mdgui_identity_command} COMMAND_ERROR_IS_FATAL ANY)
add_custom_target(mdgui_build_identity COMMAND ${mdgui_identity_command}
    BYPRODUCTS "${CMAKE_CURRENT_BINARY_DIR}/generated/mdgui_build_id.h"
        "${CMAKE_CURRENT_BINARY_DIR}/BUILD-ID.txt" VERBATIM)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_BINARY_DIR)
    message(FATAL_ERROR "Use an external build directory: cmake -S . -B ../mdgui-build")
endif()

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTORCC ON)
# AUTOMOC has its own process pool; keep it serial on the Atom host too.
set(CMAKE_AUTOGEN_PARALLEL 1)

find_package(Qt6 6.4 REQUIRED COMPONENTS Core Gui Widgets Svg Xml PrintSupport)
if(WIN32)
    # Never accidentally link the Linux pkg-config library into a cross build.
    find_package(libzip 1.6 CONFIG REQUIRED)
    set(mdgui_zip_target libzip::zip)
else()
    find_package(PkgConfig REQUIRED)
    pkg_check_modules(LIBZIP REQUIRED IMPORTED_TARGET libzip>=1.6)
    set(mdgui_zip_target PkgConfig::LIBZIP)
endif()
include(CTest)
include(GNUInstallDirs)
set(CMAKE_INSTALL_DEFAULT_DIRECTORY_PERMISSIONS
    OWNER_READ OWNER_WRITE OWNER_EXECUTE GROUP_READ GROUP_EXECUTE WORLD_READ WORLD_EXECUTE)

add_subdirectory(third_party)
add_library(mdgui_math_engine STATIC src/preview/math_renderer.cpp)
target_include_directories(mdgui_math_engine PRIVATE src)
target_link_libraries(mdgui_math_engine PRIVATE mdgui_microtex)

add_library(mdgui_core STATIC
    src/diagnostics/tool_probe.cpp
    src/diagnostics/tool_paths.cpp
    src/diagnostics/tool_paths.h
    src/diagnostics/pandoc_checks.cpp
    src/diagnostics/pandoc_checks.h
    src/diagnostics/mermaid_checks.cpp
    src/diagnostics/mermaid_checks.h
    src/diagnostics/pdf_checks.cpp
    src/diagnostics/pdf_checks.h
    src/app/tool_paths_dialog.cpp
    src/app/tool_paths_dialog.h
    src/diagnostics/tool_probe.h
    src/app/dependency_dialog.cpp
    src/app/dependency_dialog.h
    assets/actions.qrc
    assets/export_filters.qrc
    src/app/action_icons.cpp
    src/app/action_icons.h
    src/app/interface_theme.cpp
    src/app/interface_theme.h
    src/app/print_dialog.cpp
    src/app/print_dialog.h
    src/printing/print_document.cpp
    src/printing/print_document.h
    src/app/font_family_picker.cpp
    src/app/font_family_picker.h
    src/app/export_page_widget.cpp
    src/app/export_page_widget.h
    src/app/export_profile_widget.cpp
    src/app/export_profile_widget.h
    src/app/export_paragraph_widget.cpp
    src/app/export_paragraph_widget.h
    src/app/export_odt_text_widget.cpp
    src/app/export_odt_text_widget.h
    src/app/export_html_text_widget.cpp
    src/app/export_html_text_widget.h
    src/app/export_epub_text_widget.cpp
    src/app/export_epub_text_widget.h
    src/app/export_diagram_widget.cpp
    src/app/export_diagram_widget.h
    src/app/main_window.cpp
    src/app/main_window.h
    src/app/recovery_dialog.cpp
    src/app/recovery_dialog.h
    src/app/save_as_dialog.cpp
    src/app/save_as_dialog.h
    src/app/document_changes_bar.cpp
    src/app/document_changes_bar.h
    src/app/document_navigation.cpp
    src/app/document_navigation.h
    src/app/workspace_actions.cpp
    src/app/workspace_actions.h
    src/app/attachment_dialog.cpp
    src/app/attachment_dialog.h
    src/app/link_rewrite_dialog.cpp
    src/app/link_rewrite_dialog.h
    src/app/project_search_dialog.cpp
    src/app/project_search_dialog.h
    src/app/project_replace_dialog.cpp
    src/app/project_replace_dialog.h
    src/document/document_session.cpp
    src/document/document_session.h
    src/document/document_manager.cpp
    src/document/document_manager.h
    src/document/document_recovery.cpp
    src/document/document_recovery.h
    src/document/source_edit.h
    src/document/source_patch.cpp
    src/document/source_patch.h
    src/document/text_search.cpp
    src/document/text_search.h
    src/document/document_index.cpp
    src/document/document_index.h
    src/document/document_links.cpp
    src/document/document_links.h
    src/document/document_save_as.cpp
    src/document/document_save_as.h
    src/document/document_file_monitor.cpp
    src/document/document_file_monitor.h
    src/document/document_images.cpp
    src/document/document_images.h
    src/document/document_statistics.cpp
    src/document/document_statistics.h
    src/document/markdown_math.cpp
    src/document/markdown_math.h
    src/preview/math_renderer.h
    src/preview/math_markup.cpp
    src/preview/math_markup.h
    src/preview/image_markup.cpp
    src/preview/image_markup.h
    src/document/markdown_fences.cpp
    src/document/markdown_fences.h
    src/editor/markdown_editor.cpp
    src/editor/markdown_editor.h
    src/editor/markdown_highlighter.cpp
    src/editor/markdown_highlighter.h
    src/export/export_service.cpp
    src/export/export_service.h
    src/export/export_profiles.cpp
    src/export/export_profiles.h
    src/export/export_preparation.cpp
    src/export/export_preparation.h
    src/export/mathml_export.cpp
    src/export/mathml_export.h
    src/export/page_options.cpp
    src/export/page_options.h
    src/export/paragraph_options.cpp
    src/export/paragraph_options.h
    src/export/pdf_text_options.cpp
    src/export/pdf_text_options.h
    src/export/math_pdf.cpp
    src/export/math_pdf.h
    src/export/odt_text_options.cpp
    src/export/odt_text_options.h
    src/export/html_text_options.cpp
    src/export/html_text_options.h
    src/export/epub_text_options.cpp
    src/export/epub_text_options.h
    src/export/html_styles.cpp
    src/export/html_styles.h
    src/export/latex_styles.cpp
    src/export/latex_styles.h
    src/export/odt_styles.cpp
    src/export/odt_styles.h
    src/export/odt_math.cpp
    src/export/odt_math.h
    src/export/diagram_pages.cpp
    src/export/diagram_pages.h
    src/preview/markdown_preview.cpp
    src/preview/markdown_preview.h
    src/preview/image_viewer.cpp
    src/preview/image_viewer.h
    src/preview/preview_worker.cpp
    src/preview/preview_worker.h
    src/preview/code_tokens.cpp
    src/preview/code_tokens.h
    src/preview/mermaid_renderer.cpp
    src/preview/mermaid_renderer.h
    src/preview/svg_text.cpp
    src/preview/svg_text.h
    src/preview/svg_routes.cpp
    src/preview/svg_routes.h
    src/preview/svg_groups.cpp
    src/preview/svg_groups.h
    src/preview/preview_markup.cpp
    src/preview/preview_markup.h
    src/workspace/layout_store.cpp
    src/workspace/layout_store.h
    src/workspace/workspace_model.cpp
    src/workspace/workspace_model.h
    src/workspace/workspace_controller.cpp
    src/workspace/workspace_controller.h
    src/workspace/workspace_links.cpp
    src/workspace/workspace_links.h
    src/workspace/attachment_check.cpp
    src/workspace/attachment_check.h
    src/workspace/project_files.cpp
    src/workspace/project_files.h
    src/workspace/project_job.cpp
    src/workspace/project_job.h
    src/workspace/project_search.cpp
    src/workspace/project_search.h
    src/workspace/project_replace.cpp
    src/workspace/project_replace.h
    src/workspace/project_transaction.cpp
    src/workspace/project_transaction.h
    src/workspace/link_rewrite.cpp
    src/workspace/link_rewrite.h
)
target_include_directories(mdgui_core PUBLIC src)
target_include_directories(mdgui_core PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
add_dependencies(mdgui_core mdgui_build_identity)
target_link_libraries(mdgui_core PUBLIC Qt6::Core Qt6::Gui Qt6::Widgets Qt6::Svg Qt6::Xml Qt6::PrintSupport
    ${mdgui_zip_target} PRIVATE mdgui_math_engine)
set(mdgui_mermaid_name mmdr)
if(WIN32)
    set(mdgui_mermaid_name mmdr.exe)
endif()
file(RELATIVE_PATH mdgui_mermaid_relative "${CMAKE_INSTALL_FULL_BINDIR}"
    "${CMAKE_INSTALL_FULL_LIBEXECDIR}/mdgui/${mdgui_mermaid_name}")
set_source_files_properties(src/preview/mermaid_renderer.cpp PROPERTIES
    COMPILE_DEFINITIONS "MDGUI_MERMAID_RELATIVE_PATH=\"${mdgui_mermaid_relative}\"")
if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(mdgui_core PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
    target_compile_options(mdgui_math_engine PRIVATE -Wall -Wextra -Wpedantic -Wconversion -Wshadow)
endif()

add_executable(mdgui src/app/main.cpp assets/application.qrc)
target_include_directories(mdgui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
if(WIN32)
    enable_language(RC)
    configure_file(assets/windows/mdgui.rc.in "${CMAKE_CURRENT_BINARY_DIR}/mdgui.rc" @ONLY)
    target_sources(mdgui PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/mdgui.rc")
    set_source_files_properties("${CMAKE_CURRENT_BINARY_DIR}/mdgui.rc" PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/assets/windows/mdgui.ico")
    set_target_properties(mdgui PROPERTIES WIN32_EXECUTABLE TRUE)
endif()
target_link_libraries(mdgui PRIVATE mdgui_core)

install(TARGETS mdgui RUNTIME DESTINATION ${CMAKE_INSTALL_BINDIR})
if(NOT WIN32)
    install(FILES assets/mdgui.desktop DESTINATION ${CMAKE_INSTALL_DATADIR}/applications)
    install(FILES assets/icons/mdgui.svg
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/scalable/apps)
    install(FILES assets/icons/mdgui.png
        DESTINATION ${CMAKE_INSTALL_DATADIR}/icons/hicolor/256x256/apps)
endif()
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS README.md)
file(READ "${CMAKE_CURRENT_SOURCE_DIR}/README.md" mdgui_installed_readme)
file(GENERATE OUTPUT "${CMAKE_CURRENT_BINARY_DIR}/installed-docs/README.md"
    CONTENT "${mdgui_installed_readme}")
install(FILES "${CMAKE_CURRENT_BINARY_DIR}/installed-docs/README.md" README.ru.md DEVELOPMENT_PLAN.md VERSION CHANGELOG.md
    "${CMAKE_CURRENT_BINARY_DIR}/BUILD-ID.txt"
    DESTINATION ${CMAKE_INSTALL_DOCDIR})
install(FILES docs/PREVIEW_PIPELINE.md docs/RELEASE_CHECKLIST.md docs/ODT_STYLES.md docs/EBOOK_DIAGRAMS.md
    docs/WINDOWS_BUILD.md docs/APPIMAGE_BUILD.md docs/MATH.md docs/MICROTEX.md docs/RELEASING.md
    docs/DOCUMENT_RECOVERY.md
    docs/DOCUMENT_SAVING.md
    docs/DOCUMENT_NAVIGATION.md
    docs/PROJECT_OPERATIONS.md
    docs/ATTACHMENTS.md
    docs/LINK_REWRITE.md
    docs/SEARCH.md
    docs/PROJECT_REPLACE.md
    docs/DOCUMENT_TABS.md
    docs/RUN_DIAGNOSTICS.md
    docs/CODE_FONT_SHAPING.md
    docs/RELEASE_0.3.0.md
    docs/MATHML.md docs/MATHML_EXPORT.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/docs)
install(FILES assets/fonts/math/LICENSE.txt assets/fonts/math/NOTICE.md
    DESTINATION ${CMAKE_INSTALL_DOCDIR}/assets/fonts/math)
set(MDGUI_MERMAID_EXECUTABLE "" CACHE FILEPATH
    "Optional trusted mmdr binary to include in the local installation/package")
if(MDGUI_MERMAID_EXECUTABLE)
    if(NOT EXISTS "${MDGUI_MERMAID_EXECUTABLE}" OR IS_DIRECTORY "${MDGUI_MERMAID_EXECUTABLE}")
        message(FATAL_ERROR "MDGUI_MERMAID_EXECUTABLE must point to an existing mmdr executable")
    endif()
    install(PROGRAMS "${MDGUI_MERMAID_EXECUTABLE}"
        DESTINATION ${CMAKE_INSTALL_LIBEXECDIR}/mdgui RENAME ${mdgui_mermaid_name})
    install(FILES docs/third-party/mmdr-LICENSE.txt
        DESTINATION ${CMAKE_INSTALL_DOCDIR}/third-party)
endif()

# Export tools are optional; do not pull a large TeX installation into the editor.
set(MDGUI_PACKAGE_MAINTAINER "Local MDGUI build" CACHE STRING
    "Debian package maintainer (set Name <email> before public distribution)")
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
else()
    set(CPACK_GENERATOR "DEB")
endif()
set(CPACK_PACKAGE_NAME "mdgui")
set(CPACK_PACKAGE_VERSION ${PROJECT_VERSION})
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "Native Markdown editor for Linux using Qt Widgets")
set(CPACK_PACKAGE_CONTACT "${MDGUI_PACKAGE_MAINTAINER}")
if(WIN32)
    set(CPACK_PACKAGING_INSTALL_PREFIX "/")
else()
    set(CPACK_PACKAGING_INSTALL_PREFIX "/usr")
endif()
set(CPACK_THREADS 1)
set(CPACK_STRIP_FILES TRUE)
set(CPACK_DEBIAN_FILE_NAME DEB-DEFAULT)
set(CPACK_DEBIAN_PACKAGE_SECTION "editors")
set(CPACK_DEBIAN_PACKAGE_SHLIBDEPS ON)
set(CPACK_DEBIAN_PACKAGE_DEPENDS "qt6-qpa-plugins")
set(CPACK_DEBIAN_PACKAGE_RECOMMENDS "qt6-wayland, qt6-translations-l10n, qt6-svg-plugins")
set(CPACK_DEBIAN_PACKAGE_SUGGESTS "pandoc, texlive-xetex, fonts-dejavu-core")
include(CPack)

if(BUILD_TESTING)
    find_package(Python3 QUIET COMPONENTS Interpreter)
    if(Python3_Interpreter_FOUND)
        add_test(NAME mdgui_build_identity_tests COMMAND "${Python3_EXECUTABLE}" -B
            "${CMAKE_CURRENT_SOURCE_DIR}/tests/integration/build_identity_tests.py")
        set_tests_properties(mdgui_build_identity_tests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    endif()
    find_package(Qt6 REQUIRED COMPONENTS Test)
    add_executable(mdgui_pdf_pipeline_fixture tests/helpers/pdf_pipeline_fixture.cpp)
    target_link_libraries(mdgui_pdf_pipeline_fixture PRIVATE Qt6::Gui)
    add_executable(mdgui_pdf_pipeline_tests tests/unit/pdf_pipeline_tests.cpp)
    target_link_libraries(mdgui_pdf_pipeline_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_pdf_pipeline_tests PRIVATE
        MDGUI_PIPELINE_FIXTURE="$<TARGET_FILE:mdgui_pdf_pipeline_fixture>"
        MDGUI_PDF_FIXTURE="$<TARGET_FILE:mdgui_pdf_engine_fixture>")
    add_dependencies(mdgui_pdf_pipeline_tests mdgui_pdf_pipeline_fixture mdgui_pdf_engine_fixture)
    add_test(NAME mdgui_pdf_pipeline_tests COMMAND mdgui_pdf_pipeline_tests)
    set_tests_properties(mdgui_pdf_pipeline_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    add_executable(mdgui_pdf_engine_fixture tests/helpers/pdf_engine_fixture.cpp)
    target_link_libraries(mdgui_pdf_engine_fixture PRIVATE Qt6::Gui)
    add_executable(mdgui_pdf_checks_tests tests/unit/pdf_checks_tests.cpp)
    target_link_libraries(mdgui_pdf_checks_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_pdf_checks_tests PRIVATE MDGUI_PDF_FIXTURE="$<TARGET_FILE:mdgui_pdf_engine_fixture>")
    add_dependencies(mdgui_pdf_checks_tests mdgui_pdf_engine_fixture)
    add_test(NAME mdgui_pdf_checks_tests COMMAND mdgui_pdf_checks_tests)
    set_tests_properties(mdgui_pdf_checks_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_mermaid_checks_tests tests/unit/mermaid_checks_tests.cpp)
    target_link_libraries(mdgui_mermaid_checks_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_mermaid_checks_tests PRIVATE
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>"
        MDGUI_TOOL_FIXTURE="$<TARGET_FILE:mdgui_tool_version_fixture>")
    add_dependencies(mdgui_mermaid_checks_tests mdgui_fake_mermaid mdgui_tool_version_fixture)
    add_test(NAME mdgui_mermaid_checks_tests COMMAND mdgui_mermaid_checks_tests)
    set_tests_properties(mdgui_mermaid_checks_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_pandoc_checks_tests tests/unit/pandoc_checks_tests.cpp)
    target_link_libraries(mdgui_pandoc_checks_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_pandoc_checks_tests COMMAND mdgui_pandoc_checks_tests)
    set_tests_properties(mdgui_pandoc_checks_tests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_tool_paths_tests tests/unit/tool_paths_tests.cpp)
    target_link_libraries(mdgui_tool_paths_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_tool_paths_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_tool_paths_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_test(NAME mdgui_tool_paths_tests COMMAND mdgui_tool_paths_tests)
    add_test(NAME mdgui_tool_paths_hidpi_tests COMMAND mdgui_tool_paths_tests applyCancelAndBusy)
    set_tests_properties(mdgui_tool_paths_hidpi_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_tool_paths_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    add_executable(mdgui_tool_version_fixture tests/helpers/tool_version_fixture.cpp)
    target_link_libraries(mdgui_tool_version_fixture PRIVATE Qt6::Core)
    add_executable(mdgui_tool_probe_tests tests/unit/tool_probe_tests.cpp)
    target_link_libraries(mdgui_tool_probe_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_tool_probe_tests PRIVATE MDGUI_TOOL_FIXTURE="$<TARGET_FILE:mdgui_tool_version_fixture>")
    add_dependencies(mdgui_tool_probe_tests mdgui_tool_version_fixture)
    add_test(NAME mdgui_tool_probe_tests COMMAND mdgui_tool_probe_tests)
    add_test(NAME mdgui_tool_probe_hidpi_tests COMMAND mdgui_tool_probe_tests dialogAndClipboard menuPreservesDocument)
    set_tests_properties(mdgui_tool_probe_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_tool_probe_hidpi_tests PROPERTIES ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 90 RUN_SERIAL TRUE)
    add_executable(mdgui_reader_exports tests/integration/reader_exports.cpp)
    target_link_libraries(mdgui_reader_exports PRIVATE mdgui_core)
    add_executable(mdgui_odt_math_exports tests/integration/odt_math_exports.cpp)
    target_link_libraries(mdgui_odt_math_exports PRIVATE mdgui_core)
    add_executable(mdgui_vector_math tests/integration/vector_math.cpp)
    target_link_libraries(mdgui_vector_math PRIVATE mdgui_core)
    add_executable(mdgui_mathml_input tests/integration/mathml_input.cpp)
    target_link_libraries(mdgui_mathml_input PRIVATE mdgui_core)
    add_executable(mdgui_vector_math_tests tests/unit/vector_math_tests.cpp)
    target_link_libraries(mdgui_vector_math_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_vector_math_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME mdgui_vector_math_tests COMMAND mdgui_vector_math_tests)
    set_tests_properties(mdgui_vector_math_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    add_executable(mdgui_document_tabs_tests tests/unit/document_tabs_tests.cpp)
    target_link_libraries(mdgui_document_tabs_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_document_tabs_tests COMMAND mdgui_document_tabs_tests)
    add_test(NAME mdgui_document_tabs_hidpi_tests COMMAND mdgui_document_tabs_tests positionsAndPreview newAndClose)
    set_tests_properties(mdgui_document_tabs_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 150 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_document_tabs_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 90 RUN_SERIAL TRUE)
    add_executable(mdgui_project_replace_tests tests/unit/project_replace_tests.cpp)
    target_link_libraries(mdgui_project_replace_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_project_replace_tests COMMAND mdgui_project_replace_tests)
    add_test(NAME mdgui_project_replace_hidpi_tests COMMAND mdgui_project_replace_tests dialogPreviewAndApply dialogRecovery)
    set_tests_properties(mdgui_project_replace_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_project_replace_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_search_tests tests/unit/search_tests.cpp)
    target_link_libraries(mdgui_search_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_search_tests COMMAND mdgui_search_tests)
    add_test(NAME mdgui_search_hidpi_tests COMMAND mdgui_search_tests replacementUi projectDialog)
    set_tests_properties(mdgui_search_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_search_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_project_tasks_tests tests/unit/project_tasks_tests.cpp)
    target_link_libraries(mdgui_project_tasks_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_project_tasks_tests COMMAND mdgui_project_tasks_tests)
    add_test(NAME mdgui_project_tasks_hidpi_tests COMMAND mdgui_project_tasks_tests rewriteDialog)
    set_tests_properties(mdgui_project_tasks_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_project_tasks_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_attachment_tests tests/unit/attachment_tests.cpp)
    target_link_libraries(mdgui_attachment_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_attachment_tests COMMAND mdgui_attachment_tests)
    add_test(NAME mdgui_attachment_hidpi_tests COMMAND mdgui_attachment_tests dialogNavigation imageZoom)
    set_tests_properties(mdgui_attachment_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_attachment_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_project_operations_tests tests/unit/project_operations_tests.cpp)
    target_link_libraries(mdgui_project_operations_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_project_operations_tests COMMAND mdgui_project_operations_tests)
    add_test(NAME mdgui_project_operations_hidpi_tests COMMAND mdgui_project_operations_tests dialogs)
    set_tests_properties(mdgui_project_operations_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_project_operations_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_navigation_tests tests/unit/navigation_tests.cpp)
    target_link_libraries(mdgui_navigation_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_navigation_tests COMMAND mdgui_navigation_tests)
    add_test(NAME mdgui_navigation_hidpi_tests COMMAND mdgui_navigation_tests navigation scroll)
    set_tests_properties(mdgui_navigation_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_navigation_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 90 RUN_SERIAL TRUE)
    add_executable(mdgui_save_as_tests tests/unit/save_as_tests.cpp)
    target_link_libraries(mdgui_save_as_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_save_as_tests COMMAND mdgui_save_as_tests)
    add_test(NAME mdgui_save_as_hidpi_tests COMMAND mdgui_save_as_tests dialog)
    add_executable(mdgui_external_changes_tests tests/unit/external_changes_tests.cpp)
    target_link_libraries(mdgui_external_changes_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_external_changes_tests COMMAND mdgui_external_changes_tests)
    add_test(NAME mdgui_external_changes_hidpi_tests COMMAND mdgui_external_changes_tests comparison)
    set_tests_properties(mdgui_save_as_tests mdgui_external_changes_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_save_as_hidpi_tests mdgui_external_changes_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_recovery_tests tests/unit/recovery_tests.cpp)
    target_link_libraries(mdgui_recovery_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_recovery_tests COMMAND mdgui_recovery_tests)
    add_test(NAME mdgui_recovery_hidpi_tests COMMAND mdgui_recovery_tests restoreDialog laterAndDelete)
    set_tests_properties(mdgui_recovery_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_recovery_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_icon_tests tests/unit/icon_tests.cpp assets/application.qrc)
    target_include_directories(mdgui_icon_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(mdgui_icon_tests PRIVATE Qt6::Gui Qt6::Svg Qt6::Test)
    target_compile_definitions(mdgui_icon_tests PRIVATE
        MDGUI_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_test(NAME mdgui_icon_tests COMMAND mdgui_icon_tests)
    add_test(NAME mdgui_icon_hidpi_tests COMMAND mdgui_icon_tests embeddedIcon)
    set_tests_properties(mdgui_icon_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_icon_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_math_tests tests/unit/math_tests.cpp)
    target_link_libraries(mdgui_math_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_math_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME mdgui_math_tests COMMAND mdgui_math_tests)
    add_test(NAME mdgui_math_hidpi_tests COMMAND mdgui_math_tests preview editing)
    set_tests_properties(mdgui_math_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_math_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_tests tests/unit/editor_tests.cpp)
    add_executable(mdgui_image_insert_tests tests/unit/image_insert_tests.cpp)
    target_link_libraries(mdgui_image_insert_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_image_insert_tests COMMAND mdgui_image_insert_tests)
    add_test(NAME mdgui_image_insert_hidpi_tests COMMAND mdgui_image_insert_tests previewCopies)
    set_tests_properties(mdgui_image_insert_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_image_insert_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    target_link_libraries(mdgui_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    add_test(NAME mdgui_tests COMMAND mdgui_tests)
    add_executable(mdgui_workspace_tests tests/unit/workspace_tests.cpp)
    target_link_libraries(mdgui_workspace_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_workspace_tests COMMAND mdgui_workspace_tests)
    add_executable(mdgui_theme_tests tests/unit/theme_tests.cpp)
    target_link_libraries(mdgui_theme_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_theme_tests COMMAND mdgui_theme_tests)
    add_test(NAME mdgui_theme_hidpi_tests COMMAND mdgui_theme_tests switching liveChrome screenshots)
    set_tests_properties(mdgui_theme_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_theme_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_font_picker_tests tests/unit/font_picker_tests.cpp)
    target_link_libraries(mdgui_font_picker_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_font_picker_tests COMMAND mdgui_font_picker_tests)
    add_test(NAME mdgui_font_picker_hidpi_tests COMMAND mdgui_font_picker_tests exportDialog)
    set_tests_properties(mdgui_font_picker_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_font_picker_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_workflow_tests tests/unit/workflow_tests.cpp)
    target_link_libraries(mdgui_workflow_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_workflow_tests COMMAND mdgui_workflow_tests)
    add_test(NAME mdgui_workflow_hidpi_tests COMMAND mdgui_workflow_tests modesAndScreenshot)
    set_tests_properties(mdgui_workflow_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_workflow_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_document_info_tests tests/unit/document_info_tests.cpp)
    target_include_directories(mdgui_document_info_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(mdgui_document_info_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_document_info_tests COMMAND mdgui_document_info_tests)
    add_test(NAME mdgui_document_info_hidpi_tests COMMAND mdgui_document_info_tests appearance)
    set_tests_properties(mdgui_document_info_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_document_info_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_preview_tests tests/unit/preview_tests.cpp)
    target_link_libraries(mdgui_preview_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_preview_tests COMMAND mdgui_preview_tests)
    add_test(NAME mdgui_hidpi_tests COMMAND mdgui_preview_tests
        resizesAndThemeChanges keyboardFocusAndTreeOrder actionIcons tablesHaveBorders
        codeHighlighting mermaidRealDiagrams mermaidMultilineLabels outerHeadingGeometry
        unfinishedMermaid mermaidFenceEditingKeepsUndo mermaidZoomViewer)
    set_tests_properties(mdgui_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5"
        TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_hidpi_tests PROPERTIES TIMEOUT 120)
    add_executable(mdgui_launch_tests tests/integration/launch_tests.cpp)
    target_include_directories(mdgui_launch_tests PRIVATE "${CMAKE_CURRENT_BINARY_DIR}/generated")
    target_link_libraries(mdgui_launch_tests PRIVATE Qt6::Core Qt6::Test)
    target_compile_definitions(mdgui_launch_tests PRIVATE
        MDGUI_BINARY="$<TARGET_FILE:mdgui>"
        MDGUI_BUILD_ID_FILE="${CMAKE_CURRENT_BINARY_DIR}/BUILD-ID.txt"
        MDGUI_ASSET_DIR="${CMAKE_CURRENT_SOURCE_DIR}/assets")
    add_dependencies(mdgui_launch_tests mdgui)
    add_test(NAME mdgui_launch_tests COMMAND mdgui_launch_tests)
    add_executable(mdgui_corpus_check tests/integration/corpus_check.cpp)
    target_link_libraries(mdgui_corpus_check PRIVATE mdgui_core)
    find_program(DESKTOP_FILE_VALIDATE desktop-file-validate)
    if(DESKTOP_FILE_VALIDATE)
        add_test(NAME mdgui_desktop_validate
            COMMAND ${DESKTOP_FILE_VALIDATE} ${CMAKE_CURRENT_SOURCE_DIR}/assets/mdgui.desktop)
    endif()
    add_executable(mdgui_fake_converter tests/helpers/fake_converter.cpp)
    target_compile_definitions(mdgui_math_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_math_tests mdgui_fake_converter)
    target_link_libraries(mdgui_fake_converter PRIVATE Qt6::Core)
    add_executable(mdgui_pdf_math_tests tests/unit/pdf_math_tests.cpp)
    target_link_libraries(mdgui_pdf_math_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_pdf_math_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_pdf_math_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_executable(mdgui_print_tests tests/unit/print_tests.cpp)
    target_link_libraries(mdgui_print_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_print_tests PRIVATE
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_print_tests mdgui_fake_mermaid)
    add_test(NAME mdgui_print_tests COMMAND mdgui_print_tests)
    add_test(NAME mdgui_print_hidpi_tests COMMAND mdgui_print_tests preview menuCancellation)
    set_tests_properties(mdgui_print_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_print_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_mathml_export_tests tests/unit/mathml_export_tests.cpp)
    target_link_libraries(mdgui_mathml_export_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_mathml_export_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_mathml_export_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_test(NAME mdgui_mathml_export_tests COMMAND mdgui_mathml_export_tests)
    add_test(NAME mdgui_mathml_export_hidpi_tests COMMAND mdgui_mathml_export_tests dialog)
    set_tests_properties(mdgui_mathml_export_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_mathml_export_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_odt_math_tests tests/unit/odt_math_tests.cpp)
    target_link_libraries(mdgui_odt_math_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_odt_math_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_odt_math_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_test(NAME mdgui_odt_math_tests COMMAND mdgui_odt_math_tests)
    add_test(NAME mdgui_odt_math_hidpi_tests COMMAND mdgui_odt_math_tests dialog)
    set_tests_properties(mdgui_odt_math_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_odt_math_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_test(NAME mdgui_pdf_math_tests COMMAND mdgui_pdf_math_tests)
    add_test(NAME mdgui_pdf_math_hidpi_tests COMMAND mdgui_pdf_math_tests dialog)
    set_tests_properties(mdgui_pdf_math_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 240 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_pdf_math_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_table_tests tests/unit/table_tests.cpp)
    target_link_libraries(mdgui_table_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_table_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_TABLE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_tables.lua"
        MDGUI_TABLE_INSPECTOR="${CMAKE_CURRENT_SOURCE_DIR}/tests/helpers/table_ast.lua"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_table_tests mdgui_fake_converter)
    add_test(NAME mdgui_table_tests COMMAND mdgui_table_tests)
    set_tests_properties(mdgui_table_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    add_executable(mdgui_code_wrap_tests tests/unit/code_wrap_tests.cpp)
    target_link_libraries(mdgui_code_wrap_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_wrap_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua"
        MDGUI_AST_INSPECTOR="${CMAKE_CURRENT_SOURCE_DIR}/tests/helpers/table_ast.lua"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_code_wrap_tests mdgui_fake_converter)
    add_test(NAME mdgui_code_wrap_tests COMMAND mdgui_code_wrap_tests)
    set_tests_properties(mdgui_code_wrap_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 360 RUN_SERIAL TRUE)
    add_executable(mdgui_code_limit_tests tests/unit/code_limit_tests.cpp)
    target_link_libraries(mdgui_code_limit_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_limit_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_limit_tests COMMAND mdgui_code_limit_tests)
    set_tests_properties(mdgui_code_limit_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 600 RUN_SERIAL TRUE)
    add_executable(mdgui_code_width_tests tests/unit/code_width_tests.cpp)
    target_link_libraries(mdgui_code_width_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_width_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_width_tests COMMAND mdgui_code_width_tests)
    set_tests_properties(mdgui_code_width_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 360 RUN_SERIAL TRUE)
    add_executable(mdgui_code_glyph_tests tests/unit/code_glyph_tests.cpp)
    target_link_libraries(mdgui_code_glyph_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_glyph_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_glyph_tests COMMAND mdgui_code_glyph_tests)
    set_tests_properties(mdgui_code_glyph_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 480 RUN_SERIAL TRUE)
    add_executable(mdgui_code_cluster_tests tests/unit/code_cluster_tests.cpp)
    target_link_libraries(mdgui_code_cluster_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_cluster_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_cluster_tests COMMAND mdgui_code_cluster_tests)
    set_tests_properties(mdgui_code_cluster_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 1500 RUN_SERIAL TRUE)
    add_executable(mdgui_code_style_cluster_tests tests/unit/code_style_cluster_tests.cpp)
    target_link_libraries(mdgui_code_style_cluster_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_style_cluster_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_style_cluster_tests COMMAND mdgui_code_style_cluster_tests)
    set_tests_properties(mdgui_code_style_cluster_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 1200 RUN_SERIAL TRUE)
    add_executable(mdgui_code_unicode_prefix_tests tests/unit/code_unicode_prefix_tests.cpp)
    target_link_libraries(mdgui_code_unicode_prefix_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_code_unicode_prefix_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_unicode_prefix_tests COMMAND mdgui_code_unicode_prefix_tests)
    set_tests_properties(mdgui_code_unicode_prefix_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 480 RUN_SERIAL TRUE)
    add_executable(mdgui_code_style_chain_tests tests/unit/code_style_chain_tests.cpp)
    target_link_libraries(mdgui_code_style_chain_tests PRIVATE Qt6::Test)
    target_compile_definitions(mdgui_code_style_chain_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_style_chain_tests COMMAND mdgui_code_style_chain_tests)
    set_tests_properties(mdgui_code_style_chain_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 720 RUN_SERIAL TRUE)
    add_executable(mdgui_code_escaped_prefix_tests tests/unit/code_escaped_prefix_tests.cpp)
    target_link_libraries(mdgui_code_escaped_prefix_tests PRIVATE Qt6::Test)
    target_compile_definitions(mdgui_code_escaped_prefix_tests PRIVATE
        MDGUI_CODE_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_code.lua")
    add_test(NAME mdgui_code_escaped_prefix_tests COMMAND mdgui_code_escaped_prefix_tests)
    set_tests_properties(mdgui_code_escaped_prefix_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 480 RUN_SERIAL TRUE)
    add_executable(mdgui_actualtext_position_tests tests/unit/actualtext_position_tests.cpp)
    target_link_libraries(mdgui_actualtext_position_tests PRIVATE Qt6::Gui Qt6::Test)
    target_compile_definitions(mdgui_actualtext_position_tests PRIVATE
        MDGUI_POSITION_FIXTURE="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures/pdf-actualtext-positioning.tex")
    add_test(NAME mdgui_actualtext_position_tests COMMAND mdgui_actualtext_position_tests)
    set_tests_properties(mdgui_actualtext_position_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    add_executable(mdgui_text_wrap_tests tests/unit/text_wrap_tests.cpp)
    target_link_libraries(mdgui_text_wrap_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_text_wrap_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_WRAP_FILTER="${CMAKE_CURRENT_SOURCE_DIR}/assets/export/latex_paragraphs.lua"
        MDGUI_AST_INSPECTOR="${CMAKE_CURRENT_SOURCE_DIR}/tests/helpers/table_ast.lua"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_text_wrap_tests mdgui_fake_converter)
    add_test(NAME mdgui_text_wrap_tests COMMAND mdgui_text_wrap_tests)
    set_tests_properties(mdgui_text_wrap_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 360 RUN_SERIAL TRUE)
    add_executable(mdgui_export_tests tests/unit/export_tests.cpp)
    target_link_libraries(mdgui_export_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_export_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_export_tests mdgui_fake_converter)
    add_executable(mdgui_fake_mermaid tests/helpers/fake_mermaid.cpp)
    target_compile_definitions(mdgui_math_tests PRIVATE
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_math_tests mdgui_fake_mermaid)
    target_compile_definitions(mdgui_fake_mermaid PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures")
    target_link_libraries(mdgui_fake_mermaid PRIVATE Qt6::Core)
    add_executable(mdgui_corpus_check_tests tests/integration/corpus_check_tests.cpp)
    target_link_libraries(mdgui_corpus_check_tests PRIVATE Qt6::Core Qt6::Gui Qt6::Test)
    target_compile_definitions(mdgui_corpus_check_tests PRIVATE
        MDGUI_CORPUS_CHECK="$<TARGET_FILE:mdgui_corpus_check>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_corpus_check_tests mdgui_corpus_check mdgui_fake_mermaid)
    add_test(NAME mdgui_corpus_check_tests COMMAND mdgui_corpus_check_tests)
    set_tests_properties(mdgui_corpus_check_tests PROPERTIES TIMEOUT 90 RUN_SERIAL TRUE)
    target_compile_definitions(mdgui_preview_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_preview_tests mdgui_fake_mermaid)
    add_executable(mdgui_mermaid_fence_tests tests/unit/mermaid_fence_tests.cpp)
    target_link_libraries(mdgui_mermaid_fence_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_mermaid_fence_tests PRIVATE
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>"
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_mermaid_fence_tests mdgui_fake_mermaid mdgui_fake_converter)
    add_test(NAME mdgui_mermaid_fence_tests COMMAND mdgui_mermaid_fence_tests)
    add_test(NAME mdgui_mermaid_fence_hidpi_tests
        COMMAND mdgui_mermaid_fence_tests preview neighbours editing
        quotedList quotedListBoundaries tabbedQuote tabbedQuoteBoundaries
        spacedQuoteBoundaries spacedQuoteClosing
        tabbedList tabbedListBoundaries quotedTabList quotedTabListBoundaries excessiveListPadding
        spaceListPadding outerTabListBoundaries listTabQuote listTabQuoteBoundaries
        mixedTabQuoteBoundaries)
    set_tests_properties(mdgui_mermaid_fence_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 60 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_mermaid_fence_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_mermaid_group_tests tests/unit/mermaid_group_tests.cpp)
    target_link_libraries(mdgui_mermaid_group_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_mermaid_group_tests PRIVATE
        MDGUI_FIXTURE_DIR="${CMAKE_CURRENT_SOURCE_DIR}/tests/fixtures"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_mermaid_group_tests mdgui_fake_mermaid)
    add_test(NAME mdgui_mermaid_group_tests COMMAND mdgui_mermaid_group_tests)
    add_test(NAME mdgui_mermaid_group_hidpi_tests
        COMMAND mdgui_mermaid_group_tests geometry multilineGeometry)
    set_tests_properties(mdgui_mermaid_group_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_mermaid_group_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    target_compile_definitions(mdgui_export_tests PRIVATE
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_export_tests mdgui_fake_mermaid)
    add_test(NAME mdgui_export_tests COMMAND mdgui_export_tests)
    add_executable(mdgui_paragraph_tests tests/unit/paragraph_tests.cpp)
    target_link_libraries(mdgui_paragraph_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_paragraph_tests PRIVATE
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_paragraph_tests mdgui_fake_mermaid)
    add_test(NAME mdgui_paragraph_tests COMMAND mdgui_paragraph_tests)
    add_executable(mdgui_export_profile_tests tests/unit/export_profile_tests.cpp)
    target_link_libraries(mdgui_export_profile_tests PRIVATE mdgui_core Qt6::Test)
    add_test(NAME mdgui_export_profile_tests COMMAND mdgui_export_profile_tests)
    add_test(NAME mdgui_export_profile_hidpi_tests COMMAND mdgui_export_profile_tests dialogWorkflow)
    set_tests_properties(mdgui_export_profile_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 90 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_export_profile_hidpi_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen;QT_SCALE_FACTOR=1.5" TIMEOUT 60 RUN_SERIAL TRUE)
    add_executable(mdgui_font_tests tests/unit/font_tests.cpp)
    target_link_libraries(mdgui_font_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_font_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>")
    add_dependencies(mdgui_font_tests mdgui_fake_converter)
    add_test(NAME mdgui_font_tests COMMAND mdgui_font_tests)
    set_tests_properties(mdgui_font_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    add_executable(mdgui_odt_font_tests tests/unit/odt_font_tests.cpp)
    target_link_libraries(mdgui_odt_font_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_odt_font_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_odt_font_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_test(NAME mdgui_odt_font_tests COMMAND mdgui_odt_font_tests)
    set_tests_properties(mdgui_odt_font_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)
    add_executable(mdgui_html_font_tests tests/unit/html_font_tests.cpp)
    target_link_libraries(mdgui_html_font_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_html_font_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_html_font_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_test(NAME mdgui_html_font_tests COMMAND mdgui_html_font_tests)
    set_tests_properties(mdgui_html_font_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)
    add_executable(mdgui_epub_font_tests tests/unit/epub_font_tests.cpp)
    target_link_libraries(mdgui_epub_font_tests PRIVATE mdgui_core Qt6::Test)
    target_compile_definitions(mdgui_epub_font_tests PRIVATE
        MDGUI_FAKE_CONVERTER="$<TARGET_FILE:mdgui_fake_converter>"
        MDGUI_FAKE_MERMAID="$<TARGET_FILE:mdgui_fake_mermaid>")
    add_dependencies(mdgui_epub_font_tests mdgui_fake_converter mdgui_fake_mermaid)
    add_test(NAME mdgui_epub_font_tests COMMAND mdgui_epub_font_tests)
    set_tests_properties(mdgui_epub_font_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 120 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_paragraph_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen" TIMEOUT 180 RUN_SERIAL TRUE)
    set_tests_properties(mdgui_tests mdgui_workspace_tests mdgui_preview_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 60
        RUN_SERIAL TRUE)
    set_tests_properties(mdgui_export_tests PROPERTIES
        ENVIRONMENT "QT_QPA_PLATFORM=offscreen"
        TIMEOUT 240
        RUN_SERIAL TRUE)
    set_tests_properties(mdgui_preview_tests PROPERTIES TIMEOUT 120)
    set_tests_properties(mdgui_launch_tests PROPERTIES TIMEOUT 60 RUN_SERIAL TRUE)
endif()
