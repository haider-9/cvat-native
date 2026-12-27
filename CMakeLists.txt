cmake_minimum_required(VERSION 3.21)

project(cvat-native
    VERSION 0.2.19
    DESCRIPTION "Native Qt6 annotation client for a CVAT backend"
    LANGUAGES CXX
)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
set(CMAKE_AUTOMOC ON)
set(CMAKE_POSITION_INDEPENDENT_CODE ON)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(NOT CMAKE_BUILD_TYPE AND NOT CMAKE_CONFIGURATION_TYPES)
    set(CMAKE_BUILD_TYPE RelWithDebInfo CACHE STRING "Build type" FORCE)
endif()

option(CVATNATIVE_BUILD_TESTS "Build unit tests" ON)
option(CVATNATIVE_ENABLE_ASAN "Enable AddressSanitizer and UBSan" OFF)

find_package(Qt6 6.5 REQUIRED COMPONENTS
    Core
    Gui
    Network
    Widgets
    Sql
    Concurrent
)

qt_standard_project_setup()

if(CVATNATIVE_ENABLE_ASAN)
    if(MSVC)
        message(FATAL_ERROR "CVATNATIVE_ENABLE_ASAN requires GCC/Clang sanitizer support")
    endif()
    add_compile_options(-fsanitize=address,undefined -fno-omit-frame-pointer)
    add_link_options(-fsanitize=address,undefined)
endif()

add_library(cvat_core STATIC
    # Q_OBJECT headers must be listed so AUTOMOC generates their meta-objects.
    include/cvatnative/api/ApiClient.h
    include/cvatnative/media/MediaService.h
    include/cvatnative/annotation/AnnotationModel.h
    include/cvatnative/core/UpdateChecker.h

    src/core/Logging.cpp
    src/core/Settings.cpp
    src/core/Credentials.cpp
    src/core/UpdateChecker.cpp

    src/api/ApiClient.cpp
    src/api/Models.cpp
    src/api/AuthApi.cpp
    src/api/UsersApi.cpp
    src/api/ProjectsApi.cpp
    src/api/OrganizationsApi.cpp
    src/api/TasksApi.cpp
    src/api/JobsApi.cpp
    src/api/AnnotationsApi.cpp
    src/api/LabelsApi.cpp
    src/api/MediaApi.cpp

    src/model/Annotation.cpp

    src/storage/LocalStore.cpp
    src/storage/RecoveryStore.cpp

    src/media/FrameCache.cpp
    src/media/MediaService.cpp

    src/annotation/Geometry.cpp
    src/annotation/AnnotationModel.cpp
)

target_include_directories(cvat_core PUBLIC include)
target_link_libraries(cvat_core PUBLIC
    Qt6::Core
    Qt6::Gui
    Qt6::Network
    Qt6::Sql
    Qt6::Concurrent
)
if(WIN32)
    target_link_libraries(cvat_core PUBLIC advapi32)
endif()
target_compile_definitions(cvat_core PUBLIC
    CVATNATIVE_VERSION="${PROJECT_VERSION}"
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_TO_ASCII
)
if(MSVC)
    target_compile_options(cvat_core PRIVATE /W4 /permissive-)
else()
    target_compile_options(cvat_core PRIVATE -Wall -Wextra -Wpedantic)
endif()

add_library(cvat_ui STATIC
    include/cvatnative/ui/MainWindow.h
    include/cvatnative/ui/AnnotationCanvas.h
    include/cvatnative/ui/LabelPanel.h
    include/cvatnative/ui/SettingsDialog.h
    include/cvatnative/ui/LoginDialog.h
    include/cvatnative/ui/DashboardPage.h
    include/cvatnative/ui/JobWorkspace.h
    include/cvatnative/ui/DoorDetectorDialog.h
    include/cvatnative/ui/MiniMap.h

    src/ui/MainWindow.cpp
    src/ui/Icons.cpp
    src/ui/Appearance.cpp
    src/ui/MiniMap.cpp
    src/ui/LoginDialog.cpp
    src/ui/DashboardPage.cpp
    src/ui/JobWorkspace.cpp
    src/ui/DoorDetectorDialog.cpp
    src/ui/AnnotationCanvas.cpp
    src/ui/AnnotationItems.cpp
    src/ui/LabelPanel.cpp
    src/ui/SettingsDialog.cpp
)
target_include_directories(cvat_ui PUBLIC include)
target_link_libraries(cvat_ui PUBLIC cvat_core Qt6::Widgets)
if(MSVC)
    target_compile_options(cvat_ui PRIVATE /W4 /permissive-)
else()
    target_compile_options(cvat_ui PRIVATE -Wall -Wextra -Wpedantic)
endif()

qt_add_executable(cvat-native WIN32 src/app/main.cpp)
qt_add_resources(cvat-native app_icon
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/packaging"
    FILES packaging/cvat-native.png
)
if(WIN32)
    enable_language(RC)
    configure_file(packaging/cvat-native.rc.in
                   ${CMAKE_CURRENT_BINARY_DIR}/cvat-native.rc @ONLY)
    set_source_files_properties(${CMAKE_CURRENT_BINARY_DIR}/cvat-native.rc PROPERTIES
        OBJECT_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/packaging/cvat-native.ico")
    target_sources(cvat-native PRIVATE ${CMAKE_CURRENT_BINARY_DIR}/cvat-native.rc)
endif()
qt_add_resources(cvat-native auto_annotation
    PREFIX "/"
    BASE "${CMAKE_CURRENT_SOURCE_DIR}/src/inference"
    FILES
        src/inference/detect_dimensions.py
        src/inference/detect_doors.py
        src/inference/door_templates/single.png
        src/inference/door_templates/double.png
        src/inference/door_templates/double-upright.png
        src/inference/door_templates/double-wide.png
        src/inference/door_templates/steep.png
        src/inference/door_templates/wall.png
)
target_link_libraries(cvat-native PRIVATE cvat_ui)

if(WIN32)
    install(TARGETS cvat-native RUNTIME DESTINATION .)
    # The updater must live beside the executable: it is started detached after
    # the app exits and replaces the files in this directory.
    install(FILES packaging/updater.ps1 DESTINATION .)
else()
    file(MAKE_DIRECTORY ${CMAKE_CURRENT_BINARY_DIR}/packaging)
    configure_file(packaging/cvat-native.desktop.in
                   ${CMAKE_CURRENT_BINARY_DIR}/packaging/cvat-native.desktop @ONLY)
    install(TARGETS cvat-native RUNTIME DESTINATION bin)
    install(PROGRAMS packaging/updater.sh DESTINATION bin RENAME cvat-native-updater.sh)
    install(FILES ${CMAKE_CURRENT_BINARY_DIR}/packaging/cvat-native.desktop
            DESTINATION share/applications)
    install(FILES packaging/cvat-native.svg DESTINATION share/icons/hicolor/scalable/apps)
endif()

if(CVATNATIVE_BUILD_TESTS)
    enable_testing()
    find_package(GTest REQUIRED)

    add_executable(cvat_core_tests
        tests/test_main.cpp
        tests/test_result.cpp
        tests/test_api_client.cpp
        tests/test_annotation.cpp
        tests/test_geometry.cpp
        tests/test_local_store.cpp
        tests/test_frame_cache.cpp
        tests/test_update.cpp
        tests/test_settings.cpp
        tests/test_detector_process.cpp
    )
    target_link_libraries(cvat_core_tests PRIVATE cvat_core GTest::gtest Qt6::Network Qt6::Sql)
    if(MSVC)
        target_compile_options(cvat_core_tests PRIVATE /W4 /permissive-)
    else()
        target_compile_options(cvat_core_tests PRIVATE -Wall -Wextra -Wpedantic)
    endif()
    include(GoogleTest)
    gtest_discover_tests(cvat_core_tests)
    find_package(Python3 COMPONENTS Interpreter QUIET)
    if(Python3_Interpreter_FOUND)
        add_test(NAME MepTextDetection
                 COMMAND ${Python3_EXECUTABLE} ${CMAKE_CURRENT_SOURCE_DIR}/tests/test_mep_text.py)
    endif()
endif()
