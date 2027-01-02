# The phone app: a Qt Quick interface over the PC app's own server code (SSH, config files, services, the terminal).
# Android builds it; -DPHONE_PREVIEW=ON builds it for a PC, to look at its screens (main.cpp, --screenshot).
# Qt 6.10 or newer: its Android libraries work with memory pages of 16 KB, and it follows the phone's own changes of scale.
find_package(Qt6 6.10 REQUIRED COMPONENTS Quick QuickControls2 Network Svg)

qt_add_executable(phone
    main.cpp
    AndroidSystem.cpp
    IconImages.cpp
    JellyImages.cpp
    PhoneApp.cpp
    PhoneConfigs.cpp
    PhoneConsole.cpp
    PhoneDocker.cpp
    PhoneFiles.cpp
    PhoneGuide.cpp
    PhoneJellyfin.cpp
    PhoneNetwork.cpp
    PhoneOverview.cpp
    PhonePicture.cpp
    PhoneServer.cpp
    PhoneServices.cpp
    PhoneStay.cpp
    PhoneStore.cpp
    PhoneTailscale.cpp
    SavedFiles.cpp
    ScrollShot.cpp
    TerminalItem.cpp
    PictureHands.cpp
    ThumbImages.cpp
    TwoFingers.cpp
    ../app/DockerHost.cpp
    ../app/DockerSample.cpp
    ../app/JellyfinClient.cpp
    ../app/JellyfinSample.cpp
    ../app/ShellSession.cpp
    ../app/SshConnection.cpp
    ../app/Tailnet.cpp
    ../app/TailnetSample.cpp
    ../app/TerminalScreen.cpp
    ../app/ThemeData.cpp
    ../app/Thumbs.cpp
    ../core/Commands.cpp
    ../core/ConfigFiles.cpp
    ../core/Docker.cpp
    ../core/FileKinds.cpp
    ../core/Format.cpp
    ../core/Guide.cpp
    ../core/Health.cpp
    ../core/Jellyfin.cpp
    ../core/JobBook.cpp
    ../core/KeptFile.cpp
    ../core/RemoteOps.cpp
    ../core/ServerCare.cpp
    ../core/ServerFacts.cpp
    ../core/ServerJob.cpp
    ../core/Services.cpp
    ../core/Smart.cpp
    ../core/MediaFolders.cpp
    ../core/Ssh.cpp
    ../core/SshKeys.cpp
    ../core/Tailscale.cpp
    ../core/TailscaleWords.cpp
)
set_target_properties(phone PROPERTIES OUTPUT_NAME ${APP_NAME}-phone)

set(SCREENS
    Main Theme Icon IconButton Words Muted PillButton Toggle Field Card ListRow AppPage Scroller SheetMenu KeyRow QuestionDialog
    PropertiesDialog Toast LockPage HomePage FilesPage ConfigsPage EditorPage ConsolePage NetworkPage ServicesPage LogPage
    ServersPage ServerForm SettingsPage ThemesPage Choice Tag TailscalePage TailscaleMachine TailscaleForm TailscaleKey
    FactRow ThingCard ChipRow TabChips CommandBox AskingBar Thumb Tick FileRow FileTile BarButton DockerPage DockerContainer DockerStack DockerVariables DockerClean DockerWatch GuidePage GuideTopic GuideArticle GuideWords GuideStep GuideBlock
    LockPill LockLine OverviewPage Meter JellyfinPage JellyfinList JellyfinTitle JellyPicture JellyPoster NewKeyPage PicturePage)
set(SCREEN_FILES "")
foreach(name IN LISTS SCREENS)
    # In the module's own folder (not its qml/): only there do the files see App and Theme without importing them.
    set_source_files_properties(qml/${name}.qml PROPERTIES QT_RESOURCE_ALIAS ${name}.qml)
    list(APPEND SCREEN_FILES qml/${name}.qml)
endforeach()
set_source_files_properties(qml/Theme.qml PROPERTIES QT_QML_SINGLETON_TYPE TRUE)
qt_add_qml_module(phone
    URI Packrat
    RESOURCE_PREFIX /qt/qml
    VERSION 1.0
    QML_FILES ${SCREEN_FILES}
    SOURCES
        PhoneApp.h
        PhoneConfigs.h
        PhoneConsole.h
        PhoneDocker.h
        PhoneFiles.h
        PhoneGuide.h
        PhoneJellyfin.h
        PhoneNetwork.h
        PhoneOverview.h
        PhonePicture.h
        PhoneServer.h
        PhoneServices.h
        PhoneStore.h
        PhoneTailscale.h
        PictureHands.h
        ScrollShot.h
        TerminalItem.h
        TwoFingers.h
)
target_include_directories(phone PRIVATE ${CMAKE_SOURCE_DIR}/src ${CMAKE_CURRENT_SOURCE_DIR})
target_compile_definitions(phone PRIVATE APP_NAME="${APP_NAME}" APP_ORG="${APP_ORG}" APP_VERSION="${APP_VERSION}")
target_link_libraries(phone PRIVATE Qt6::Quick Qt6::QuickControls2 Qt6::Network Qt6::Svg)

qt_add_resources(phone phone_resources PREFIX "/" BASE ${CMAKE_SOURCE_DIR}/resources FILES
    ${CMAKE_SOURCE_DIR}/resources/icon.svg
    ${CMAKE_SOURCE_DIR}/resources/fonts/JetBrainsMono-Regular.ttf
    ${CMAKE_SOURCE_DIR}/resources/fonts/JetBrainsMono-Bold.ttf)

file(GLOB GUIDE CONFIGURE_DEPENDS ${CMAKE_SOURCE_DIR}/resources/guide/*)
qt_add_resources(phone phone_guide PREFIX "/" BASE ${CMAKE_SOURCE_DIR}/resources FILES ${GUIDE})

if(ANDROID)
    # libssh2 and OpenSSL, built by packaging/android/build-deps.sh: <folder>/<abi>/{include,lib}.
    set(ANDROID_DEPS_DIR "" CACHE PATH "The folder packaging/android/build-deps.sh filled")
    set(DEPS "${ANDROID_DEPS_DIR}/${CMAKE_ANDROID_ARCH_ABI}")
    if(NOT EXISTS "${DEPS}/lib/libssh2.a")
        message(FATAL_ERROR "Build the libraries first (packaging/android/build-deps.sh), then pass -DANDROID_DEPS_DIR=<its folder>")
    endif()
    target_include_directories(phone PRIVATE "${DEPS}/include")
    target_link_libraries(phone PRIVATE vterm "${DEPS}/lib/libssh2.a" "${DEPS}/lib/libcrypto_3.so" log)

    # The version code grows with every release (1.2.3 -> 1002003); a dev build has 0.1.0's.
    string(REGEX MATCH "^([0-9]+)\\.([0-9]+)\\.([0-9]+)" _v "${APP_VERSION}")
    math(EXPR PHONE_VERSION_CODE "${CMAKE_MATCH_1} * 1000000 + ${CMAKE_MATCH_2} * 1000 + ${CMAKE_MATCH_3}")
    set_target_properties(phone PROPERTIES
        QT_ANDROID_PACKAGE_SOURCE_DIR ${CMAKE_SOURCE_DIR}/android
        QT_ANDROID_PACKAGE_NAME org.cincottash.packrat
        QT_ANDROID_TARGET_SDK_VERSION 36
        QT_ANDROID_MIN_SDK_VERSION 28
        QT_ANDROID_VERSION_NAME ${APP_VERSION}
        QT_ANDROID_VERSION_CODE ${PHONE_VERSION_CODE})
    # OpenSSL isn't part of Android: the app brings it, for SSH and for HTTPS (DuckDNS).
    set_property(TARGET phone APPEND PROPERTY QT_ANDROID_EXTRA_LIBS "${DEPS}/lib/libcrypto_3.so" "${DEPS}/lib/libssl_3.so")
    qt_import_plugins(phone EXCLUDE_BY_TYPE qmltooling)
elseif(WIN32)
    target_compile_definitions(phone PRIVATE UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    target_link_libraries(phone PRIVATE vterm ssh2 crypto ws2_32 crypt32 bcrypt)
else()
    target_link_libraries(phone PRIVATE vterm ssh2 crypto)
endif()

if(CMAKE_CXX_COMPILER_ID MATCHES "GNU|Clang")
    target_compile_options(phone PRIVATE -Wall -Wextra -Wno-unused-parameter)
endif()
