set(LAUNCHER_SOURCES
    Application.cpp
    ApplicationMessage.cpp
    ArchiveReader.cpp
    BaseVersionList.cpp
    Commandline.cpp
    DesktopServices.cpp
    FileSystem.cpp
    GZip.cpp
    InstanceCopyTask.cpp
    InstanceCreationTask.cpp
    InstanceGroups.cpp
    InstanceImportTask.cpp
    InstanceList.cpp
    InstancePageProvider.cpp
    InstanceStaging.cpp
    InstanceTask.cpp
    JavaCommon.cpp
    Json.cpp
    KonamiCode.cpp
    LaunchController.cpp
    LibraryUtils.cpp
    LoggedProcess.cpp
    Logging.cpp
    MMCStrings.cpp
    MMCTime.cpp
    MMCZip.cpp
    Markdown.cpp
    MessageLevel.cpp
    ModDownloadTask.cpp
    NBT.cpp
    ProcessSuspender.cpp
    QRCode.cpp
    RecursiveFileSystemWatcher.cpp
    SystemInformation.cpp
    Version.cpp
    VersionProxyModel.cpp
    icons/IconList.cpp
    icons/IconUtils.cpp
    icons/MMCIcon.cpp
    icons/ThemedIconEngine.cpp
    java/JavaChecker.cpp
    java/JavaCheckerJob.cpp
    java/JavaInstall.cpp
    java/JavaInstallList.cpp
    java/JavaUtils.cpp
    java/JavaVersion.cpp
    java/download/ArchiveExtractor.cpp
    java/download/JavaRuntime.cpp
    java/download/JavaRuntimeTasks.cpp
    launch/LaunchStep.cpp
    launch/LaunchTask.cpp
    launch/LogModel.cpp
    launch/steps/CheckJava.cpp
    launch/steps/LookupServerAddress.cpp
    launch/steps/PostLaunchCommand.cpp
    launch/steps/PreLaunchCommand.cpp
    launch/steps/QuitAfterGameStop.cpp
    launch/steps/TextPrint.cpp
    launch/steps/Update.cpp
    meta/BaseEntity.cpp
    meta/Index.cpp
    meta/JsonFormat.cpp
    meta/Version.cpp
    meta/VersionList.cpp
    minecraft/AssetsUtils.cpp
    minecraft/Component.cpp
    minecraft/ComponentUpdateTask.cpp
    minecraft/InstanceContentClassifier.cpp
    minecraft/LaunchProfile.cpp
    minecraft/Library.cpp
    minecraft/MinecraftInstance.cpp
    minecraft/MinecraftLoadAndCheck.cpp
    minecraft/MinecraftLogParser.cpp
    minecraft/MinecraftUpdate.cpp
    minecraft/MojangVersionFormat.cpp
    minecraft/OneSixVersionFormat.cpp
    minecraft/PackProfile.cpp
    minecraft/ParseUtils.cpp
    minecraft/ProfileUtils.cpp
    minecraft/Rule.cpp
    minecraft/VanillaInstanceCreationTask.cpp
    minecraft/VersionFile.cpp
    minecraft/VersionFilterData.cpp
    minecraft/World.cpp
    minecraft/WorldList.cpp
    minecraft/auth/AccountData.cpp
    minecraft/auth/AccountList.cpp
    minecraft/auth/AccountTask.cpp
    minecraft/auth/AuthRequest.cpp
    minecraft/auth/AuthSession.cpp
    minecraft/auth/AuthStep.cpp
    minecraft/auth/MinecraftAccount.cpp
    minecraft/auth/Parsers.cpp
    minecraft/auth/Yggdrasil.cpp
    minecraft/auth/flows/AuthFlow.cpp
    minecraft/auth/flows/AuthlibInjector.cpp
    minecraft/auth/flows/MSA.cpp
    minecraft/auth/flows/Offline.cpp
    minecraft/auth/steps/AuthlibInjectorStep.cpp
    minecraft/auth/steps/EntitlementsStep.cpp
    minecraft/auth/steps/GetSkinStep.cpp
    minecraft/auth/steps/LauncherLoginStep.cpp
    minecraft/auth/steps/MSAStep.cpp
    minecraft/auth/steps/MinecraftProfileStep.cpp
    minecraft/auth/steps/MinecraftProfileStepMojang.cpp
    minecraft/auth/steps/OfflineStep.cpp
    minecraft/auth/steps/XboxAuthorizationStep.cpp
    minecraft/auth/steps/XboxUserStep.cpp
    minecraft/auth/steps/YggdrasilStep.cpp
    minecraft/launch/AutoJava.cpp
    minecraft/launch/ClaimAccount.cpp
    minecraft/launch/ConfigureAuthlibInjector.cpp
    minecraft/launch/ConfigureLoki.cpp
    minecraft/launch/ConfigureYggdrasilAgent.cpp
    minecraft/launch/CreateGameFolders.cpp
    minecraft/launch/DirectJavaLaunch.cpp
    minecraft/launch/ExtractNatives.cpp
    minecraft/launch/LauncherPartLaunch.cpp
    minecraft/launch/MinecraftLaunchBuilder.cpp
    minecraft/launch/MinecraftServerTarget.cpp
    minecraft/launch/ModMinecraftJar.cpp
    minecraft/launch/PrintInstanceInfo.cpp
    minecraft/launch/ReconstructAssets.cpp
    minecraft/launch/ScanModFolders.cpp
    minecraft/launch/VerifyJavaInstall.cpp
    minecraft/mod/DataPack.cpp
    minecraft/mod/DataPackFolderModel.cpp
    minecraft/mod/Mod.cpp
    minecraft/mod/ModFolderModel.cpp
    minecraft/mod/Resource.cpp
    minecraft/mod/ResourceFolderModel.cpp
    minecraft/mod/ResourcePack.cpp
    minecraft/mod/ResourcePackFolderModel.cpp
    minecraft/mod/ShaderPack.cpp
    minecraft/mod/ShaderPackFolderModel.cpp
    minecraft/mod/TexturePack.cpp
    minecraft/mod/TexturePackFolderModel.cpp
    minecraft/mod/tasks/BasicFolderLoadTask.h
    minecraft/mod/tasks/LocalDataPackParseTask.cpp
    minecraft/mod/tasks/LocalModParseTask.cpp
    minecraft/mod/tasks/LocalModUpdateTask.cpp
    minecraft/mod/tasks/LocalResourcePackParseTask.cpp
    minecraft/mod/tasks/LocalShaderPackParseTask.cpp
    minecraft/mod/tasks/LocalTexturePackParseTask.cpp
    minecraft/mod/tasks/ModFolderLoadTask.cpp
    minecraft/services/CapeChange.cpp
    minecraft/services/SkinDelete.cpp
    minecraft/services/SkinUpload.cpp
    minecraft/update/AssetUpdateTask.cpp
    minecraft/update/FMLLibrariesTask.cpp
    minecraft/update/FoldersTask.cpp
    minecraft/update/LibrariesTask.cpp
    modplatform/CheckUpdateTask.h
    modplatform/EnsureMetadataTask.cpp
    modplatform/ModIndex.cpp
    modplatform/ModpackExportTask.cpp
    modplatform/ResolveDependenciesTask.cpp
    modplatform/atlauncher/ATLPackIndex.cpp
    modplatform/atlauncher/ATLPackInstallTask.cpp
    modplatform/atlauncher/ATLPackManifest.cpp
    modplatform/atlauncher/ATLShareCode.cpp
    modplatform/flame/FileResolvingTask.cpp
    modplatform/flame/FlameAPI.cpp
    modplatform/flame/FlameCheckUpdate.cpp
    modplatform/flame/FlameInstanceCreationTask.cpp
    modplatform/flame/FlameModIndex.cpp
    modplatform/flame/FlamePackIndex.cpp
    modplatform/flame/PackManifest.cpp
    modplatform/ftb/FTBPackInstallTask.cpp
    modplatform/ftb/FTBPackManifest.cpp
    modplatform/helpers/DownloadRecord.cpp
    modplatform/helpers/HashUtils.cpp
    modplatform/helpers/ModpackMetadata.cpp
    modplatform/helpers/NetworkModAPI.cpp
    modplatform/helpers/OverrideUtils.cpp
    modplatform/legacy_ftb/PackFetchTask.cpp
    modplatform/legacy_ftb/PackInstallTask.cpp
    modplatform/legacy_ftb/PrivatePackManager.cpp
    modplatform/modrinth/ModrinthAPI.cpp
    modplatform/modrinth/ModrinthCheckUpdate.cpp
    modplatform/modrinth/ModrinthExtraProjects.cpp
    modplatform/modrinth/ModrinthInstanceCreationTask.cpp
    modplatform/modrinth/ModrinthPackIndex.cpp
    modplatform/modrinth/ModrinthPackManifest.cpp
    modplatform/modrinth/ModrinthSource.cpp
    modplatform/packwiz/Packwiz.cpp
    modplatform/technic/SingleZipPackInstallTask.cpp
    modplatform/technic/SolderPackInstallTask.cpp
    modplatform/technic/SolderPackManifest.cpp
    modplatform/technic/TechnicPackProcessor.cpp
    mojang/PackageManifest.cpp
    net/Download.cpp
    net/FetchFlameAPIKey.cpp
    net/FileSink.cpp
    net/HttpMetaCache.cpp
    net/MetaCacheSink.cpp
    net/NetAction.cpp
    net/NetJob.cpp
    net/PasteUpload.cpp
    net/Upload.cpp
    news/NewsChecker.cpp
    news/NewsEntry.cpp
    screenshots/ImgurAlbumCreation.cpp
    screenshots/ImgurUpload.cpp
    settings/INIFile.cpp
    settings/INISettingsObject.cpp
    settings/OverrideSetting.cpp
    settings/PassthroughSetting.cpp
    settings/Setting.cpp
    settings/SettingsObject.cpp
    tasks/ConcurrentTask.cpp
    tasks/MultipleOptionsTask.cpp
    tasks/SequentialTask.cpp
    tasks/Task.cpp
    tasks/TransferProgress.cpp
    tools/BaseExternalTool.cpp
    tools/BaseProfiler.cpp
    tools/JProfiler.cpp
    tools/JVisualVM.cpp
    tools/MCEditTool.cpp
    translations/POTranslator.cpp
    translations/TranslationsModel.cpp
    ui/ColorCache.cpp
    ui/GuiUtil.cpp
    ui/InstanceWindow.cpp
    ui/MainWindow.cpp
    ui/dialogs/AboutDialog.cpp
    ui/dialogs/BlockedModsDialog.cpp
    ui/dialogs/ChooseProviderDialog.cpp
    ui/dialogs/CopyInstanceDialog.cpp
    ui/dialogs/CustomMessageBox.cpp
    ui/dialogs/ExportInstanceDialog.cpp
    ui/dialogs/IconPickerDialog.cpp
    ui/dialogs/JavaInstallDialog.cpp
    ui/dialogs/LoginDialog.cpp
    ui/dialogs/ModpackExportReviewDialog.cpp
    ui/dialogs/MSALoginDialog.cpp
    ui/dialogs/ModDownloadDialog.cpp
    ui/dialogs/ModFilterDialog.cpp
    ui/dialogs/ModUpdateDialog.cpp
    ui/dialogs/ModrinthSourceDialog.cpp
    ui/dialogs/NewComponentDialog.cpp
    ui/dialogs/NewInstanceDialog.cpp
    ui/dialogs/NewsDialog.cpp
    ui/dialogs/OfflineLoginDialog.cpp
    ui/dialogs/ProfileSelectDialog.cpp
    ui/dialogs/ProfileSetupDialog.cpp
    ui/dialogs/ProgressDialog.cpp
    ui/dialogs/ReviewMessageBox.cpp
    ui/dialogs/ScrollMessageBox.cpp
    ui/dialogs/SkinUploadDialog.cpp
    ui/dialogs/UntrustedModsDialog.cpp
    ui/dialogs/VersionSelectDialog.cpp
    ui/dialogs/WorldDataPacksDialog.cpp
    ui/instanceview/AccessibleInstanceView.cpp
    ui/instanceview/InstanceDelegate.cpp
    ui/instanceview/InstanceProxyModel.cpp
    ui/instanceview/InstanceView.cpp
    ui/instanceview/VisualGroup.cpp
    ui/pagedialog/PageDialog.cpp
    ui/pages/global/APIPage.cpp
    ui/pages/global/AccountListPage.cpp
    ui/pages/global/CustomCommandsPage.cpp
    ui/pages/global/ExternalToolsPage.cpp
    ui/pages/global/JavaPage.cpp
    ui/pages/global/LanguagePage.cpp
    ui/pages/global/LauncherPage.cpp
    ui/pages/global/MinecraftPage.cpp
    ui/pages/global/ProxyPage.cpp
    ui/pages/instance/DataPackPage.cpp
    ui/pages/instance/DownloadableResourcesPage.cpp
    ui/pages/instance/ExternalResourcesPage.cpp
    ui/pages/instance/InstanceSettingsPage.cpp
    ui/pages/instance/LogPage.cpp
    ui/pages/instance/ModFolderPage.cpp
    ui/pages/instance/NotesPage.cpp
    ui/pages/instance/OtherLogsPage.cpp
    ui/pages/instance/ResourcePackPage.cpp
    ui/pages/instance/ScreenshotsPage.cpp
    ui/pages/instance/ServersPage.cpp
    ui/pages/instance/ShaderPackPage.cpp
    ui/pages/instance/StoragePage.cpp
    ui/pages/instance/TexturePackPage.cpp
    ui/pages/instance/VersionPage.cpp
    ui/pages/instance/WorldListPage.cpp
    ui/pages/modplatform/ImportPage.cpp
    ui/pages/modplatform/LogoCache.cpp
    ui/pages/modplatform/ModModel.cpp
    ui/pages/modplatform/ModPage.cpp
    ui/pages/modplatform/VanillaPage.cpp
    ui/pages/modplatform/atlauncher/AtlFilterModel.cpp
    ui/pages/modplatform/atlauncher/AtlListModel.cpp
    ui/pages/modplatform/atlauncher/AtlOptionalModDialog.cpp
    ui/pages/modplatform/atlauncher/AtlPage.cpp
    ui/pages/modplatform/atlauncher/AtlUserInteractionSupportImpl.cpp
    ui/pages/modplatform/flame/FlameModModel.cpp
    ui/pages/modplatform/flame/FlameModPage.cpp
    ui/pages/modplatform/flame/FlameModel.cpp
    ui/pages/modplatform/flame/FlamePage.cpp
    ui/pages/modplatform/ftb/FtbFilterModel.cpp
    ui/pages/modplatform/ftb/FtbListModel.cpp
    ui/pages/modplatform/ftb/FtbPage.cpp
    ui/pages/modplatform/gtnh/GtnhPage.cpp
    ui/pages/modplatform/legacy_ftb/ListModel.cpp
    ui/pages/modplatform/legacy_ftb/Page.cpp
    ui/pages/modplatform/modrinth/ModrinthModModel.cpp
    ui/pages/modplatform/modrinth/ModrinthModPage.cpp
    ui/pages/modplatform/modrinth/ModrinthModel.cpp
    ui/pages/modplatform/modrinth/ModrinthPage.cpp
    ui/pages/modplatform/technic/TechnicModel.cpp
    ui/pages/modplatform/technic/TechnicPage.cpp
    ui/setupwizard/BaseWizardPage.h
    ui/setupwizard/JavaWizardPage.cpp
    ui/setupwizard/LanguageWizardPage.cpp
    ui/setupwizard/LoginWizardPage.cpp
    ui/setupwizard/PasteWizardPage.cpp
    ui/setupwizard/SetupWizard.cpp
    ui/themes/AssetColorSampler.cpp
    ui/themes/BrightTheme.cpp
    ui/themes/CustomTheme.cpp
    ui/themes/DarkTheme.cpp
    ui/themes/FusionTheme.cpp
    ui/themes/ITheme.cpp
    ui/themes/OledTheme.cpp
    ui/themes/SystemTheme.cpp
    ui/themes/ThemeUtils.cpp
    ui/widgets/Common.cpp
    ui/widgets/CustomCommands.cpp
    ui/widgets/IconLabel.cpp
    ui/widgets/InfoFrame.cpp
    ui/widgets/JavaSettingsWidget.cpp
    ui/widgets/LabeledToolButton.cpp
    ui/widgets/LanguageSelectionWidget.cpp
    ui/widgets/LogView.cpp
    ui/widgets/ModListView.cpp
    ui/widgets/PageContainer.cpp
    ui/widgets/ProgressWidget.cpp
    ui/widgets/ProjectItem.cpp
    ui/widgets/RemoteTextBrowser.cpp
    ui/widgets/VersionListView.cpp
    ui/widgets/VersionSelectWidget.cpp
    ui/widgets/WideBar.cpp
    updater/ExternalUpdater.h
)

if(APPLE)
    list(APPEND LAUNCHER_SOURCES
        updater/MacSparkleUpdater.h
        updater/MacSparkleUpdater.mm
    )
    set_source_files_properties(updater/MacSparkleUpdater.mm PROPERTIES
        SKIP_PRECOMPILE_HEADERS ON
        SKIP_UNITY_BUILD_INCLUSION ON
    )
elseif(WIN32 AND Qt6_VERSION VERSION_LESS "6.8.0")
    list(APPEND LAUNCHER_SOURCES ui/WinDarkmode.cpp)
endif()

if(Launcher_ENABLE_IROH)
    list(APPEND LAUNCHER_SOURCES
        p2p/InstancePackTask.cpp
        p2p/Iroh.cpp
        p2p/ModpackShareManager.cpp
        p2p/ModpackShareTask.cpp
        ui/dialogs/ShareCodeDialog.cpp
        ui/dialogs/ShareInstanceDialog.cpp
        ui/pages/global/SharedInstancesPage.cpp
    )
endif()

set(LAUNCHER_QRCS
    resources/OSX/OSX.qrc
    resources/backgrounds/backgrounds.qrc
    resources/documents/documents.qrc
    resources/flat/flat.qrc
    resources/iOS/iOS.qrc
    resources/multimc/multimc.qrc
    resources/pe_blue/pe_blue.qrc
    resources/pe_colored/pe_colored.qrc
    resources/pe_dark/pe_dark.qrc
    resources/pe_light/pe_light.qrc
    ../${Launcher_Branding_LogoQRC}
)

if(WIN32)
    set(LAUNCHER_RCS "${CMAKE_CURRENT_BINARY_DIR}/../${Launcher_Branding_WindowsRC}")
    if(MSVC OR CMAKE_CXX_SIMULATE_ID STREQUAL "MSVC")
        list(APPEND LAUNCHER_RCS "${CMAKE_CURRENT_BINARY_DIR}/../${Launcher_Branding_WindowsManifest}")
    else()
        set_source_files_properties("${LAUNCHER_RCS}" PROPERTIES
            OBJECT_DEPENDS "${CMAKE_CURRENT_BINARY_DIR}/../${Launcher_Branding_WindowsManifest}"
        )
    endif()
endif()

######## Launcher_logic Library ########
add_library(Launcher_logic STATIC ${LAUNCHER_SOURCES} ${LAUNCHER_QRCS})
set_target_properties(Launcher_logic PROPERTIES
    AUTOUIC_SEARCH_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/ui/pages/modplatform"
    COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
    UNITY_BUILD ${ENABLE_UNITY_BUILD}
)
target_include_directories(Launcher_logic PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
target_compile_definitions(Launcher_logic PUBLIC
    QT_DISABLE_DEPRECATED_UP_TO=0x060500
    QT_NO_KEYWORDS
    QT_NO_FOREACH
    QT_NO_JAVA_STYLE_ITERATORS
    QT_NO_CAST_TO_ASCII
    QT_NO_CAST_FROM_ASCII
    QT_NO_CAST_FROM_BYTEARRAY
    QT_NO_URL_CAST_FROM_STRING
    QT_NO_NARROWING_CONVERSIONS_IN_CONNECT
    QT_NO_CONTEXTLESS_CONNECT
    QT_NO_QASCONST
    QT_NO_QEXCHANGE
    QT_NO_QSNPRINTF
    QT_USE_NODISCARD_FILE_OPEN
    QT_STRICT_QLIST_ITERATORS
    QT_USE_QSTRINGBUILDER
    TOML_EXCEPTIONS=0
)
target_precompile_headers(Launcher_logic PRIVATE
    <memory>
    <utility>
    <QByteArray>
    <QDebug>
    <QDir>
    <QFile>
    <QFileInfo>
    <QIcon>
    <QJsonDocument>
    <QJsonObject>
    <QList>
    <QLoggingCategory>
    <QMap>
    <QObject>
    <QString>
    <QStringList>
    <QUrl>
    <QVariant>
    <QWidget>
)
target_link_libraries(Launcher_logic
    BuildConfig
    Launcher_murmur2
    Launcher_rainbow
    LocalPeer
    md4c
    ZLIB::ZLIB
    tomlplusplus::tomlplusplus
    Qt6::Core
    Qt6::Network
    Qt6::Concurrent
    Qt6::Gui
    Qt6::Widgets
)

if(Launcher_ENABLE_IROH)
    target_link_libraries(Launcher_logic iroh::c_ffi)
    target_compile_definitions(Launcher_logic PUBLIC LAUNCHER_ENABLE_IROH)
endif()

if(TARGET archive_static)
    target_link_libraries(Launcher_logic archive_static)
elseif(TARGET PkgConfig::libarchive)
    target_link_libraries(Launcher_logic PkgConfig::libarchive)
else()
    target_link_libraries(Launcher_logic LibArchive::LibArchive)
endif()
if(WIN32 AND Launcher_LIBARCHIVE_STATIC AND NOT TARGET archive_static)
    target_compile_definitions(Launcher_logic PRIVATE LIBARCHIVE_STATIC)
endif()

if(WIN32)
    target_link_libraries(Launcher_logic bcrypt)
elseif(APPLE)
    set(CMAKE_MACOSX_RPATH 1)
    set(CMAKE_INSTALL_RPATH "@loader_path/../Frameworks/")

    if(NOT EXISTS "${MACOSX_SPARKLE_DIR}/Sparkle.framework")
        file(DOWNLOAD "${MACOSX_SPARKLE_DOWNLOAD_URL}" "${CMAKE_BINARY_DIR}/Sparkle.tar.xz"
            EXPECTED_HASH "SHA256=${MACOSX_SPARKLE_SHA256}")
        file(ARCHIVE_EXTRACT INPUT "${CMAKE_BINARY_DIR}/Sparkle.tar.xz" DESTINATION "${MACOSX_SPARKLE_DIR}")
    endif()
    find_library(SPARKLE_FRAMEWORK Sparkle PATHS "${MACOSX_SPARKLE_DIR}" NO_DEFAULT_PATH REQUIRED)
    target_link_libraries(Launcher_logic
        "-framework AppKit"
        "-framework Foundation"
        "${SPARKLE_FRAMEWORK}"
    )
elseif(UNIX AND NOT CYGWIN)
    target_link_libraries(Launcher_logic gamemode)

    include(CMakePushCheckState)
    include(CheckCXXSymbolExists)
    include(CheckCXXSourceCompiles)
    cmake_push_check_state(RESET)
    if(CMAKE_SYSTEM_NAME STREQUAL "Linux")
        list(APPEND CMAKE_REQUIRED_DEFINITIONS -D_GNU_SOURCE)
        target_compile_definitions(Launcher_logic PRIVATE _GNU_SOURCE)
    endif()
    check_cxx_symbol_exists(copy_file_range "unistd.h" POLYMC_HAVE_COPY_FILE_RANGE)
    check_cxx_symbol_exists(statx "sys/stat.h" POLYMC_HAVE_STATX)
    check_cxx_symbol_exists(getdents64 "dirent.h" POLYMC_HAVE_GETDENTS64)
    check_cxx_symbol_exists(openat2 "fcntl.h" POLYMC_HAVE_OPENAT2)
    # glibc <sys/pidfd.h> omits __BEGIN_DECLS / __END_DECLS for C++
    check_cxx_source_compiles("
        #include <fcntl.h>
        #include <signal.h>
        #include <sys/ioctl.h>
        extern \"C\" {
        #include <sys/pidfd.h>
        }
        int main() { return pidfd_open(0, 0); }
    " POLYMC_HAVE_PIDFD_OPEN)
    check_cxx_source_compiles("
        #include <fcntl.h>
        #include <signal.h>
        #include <sys/ioctl.h>
        extern \"C\" {
        #include <sys/pidfd.h>
        }
        int main() { return pidfd_send_signal(0, 0, nullptr, 0); }
    " POLYMC_HAVE_PIDFD_SEND_SIGNAL)
    cmake_pop_check_state()
    foreach(_sym
        POLYMC_HAVE_COPY_FILE_RANGE
        POLYMC_HAVE_STATX
        POLYMC_HAVE_GETDENTS64
        POLYMC_HAVE_OPENAT2
        POLYMC_HAVE_PIDFD_OPEN
        POLYMC_HAVE_PIDFD_SEND_SIGNAL
    )
        if(${_sym})
            target_compile_definitions(Launcher_logic PRIVATE ${_sym})
        endif()
    endforeach()
endif()

######## Launcher Executable & Install ########
add_executable(${Launcher_Name} MACOSX_BUNDLE WIN32 main.cpp ${LAUNCHER_RCS})
set_target_properties(${Launcher_Name} PROPERTIES
    COMPILE_WARNING_AS_ERROR ${Launcher_WARNING_AS_ERROR}
)
target_link_libraries(${Launcher_Name} Launcher_logic)

if(DEFINED Launcher_APP_BINARY_NAME AND NOT APPLE)
    set_target_properties(${Launcher_Name} PROPERTIES OUTPUT_NAME "${Launcher_APP_BINARY_NAME}")
endif()
if(DEFINED Launcher_BINARY_RPATH)
    set_target_properties(${Launcher_Name} PROPERTIES INSTALL_RPATH "${Launcher_BINARY_RPATH}")
endif()
if(DEFINED Launcher_APP_BINARY_DEFS)
    target_compile_definitions(${Launcher_Name} PRIVATE ${Launcher_APP_BINARY_DEFS})
    target_compile_definitions(Launcher_logic PRIVATE ${Launcher_APP_BINARY_DEFS})
endif()

if(APPLE)
    include(MacOSIcon)
    MacOSIcon(${PROJECT_SOURCE_DIR}/program_info polymc ${Launcher_Name})
endif()

install(TARGETS ${Launcher_Name}
    BUNDLE DESTINATION "." COMPONENT Runtime
    LIBRARY DESTINATION "${LIBRARY_DEST_DIR}" COMPONENT Runtime
    RUNTIME DESTINATION "${BINARY_DEST_DIR}" COMPONENT Runtime
    FRAMEWORK DESTINATION "${FRAMEWORK_DEST_DIR}" COMPONENT Runtime
)

if(WIN32)
    set(_deploy_tool_options "--no-opengl-sw --no-system-d3d-compiler")
    if(Qt6_VERSION VERSION_GREATER_EQUAL "6.7.0")
        string(APPEND _deploy_tool_options " --no-system-dxc-compiler")
    endif()
    if(MINGW)
        string(APPEND _deploy_tool_options " --compiler-runtime")
    else()
        string(APPEND _deploy_tool_options " --no-compiler-runtime")
    endif()

    qt6_generate_deploy_script(
        TARGET ${Launcher_Name}
        OUTPUT_SCRIPT _polymc_deploy_script
        CONTENT "
            set(QT_DEPLOY_BIN_DIR .)
            set(QT_DEPLOY_LIB_DIR .)
            set(QT_DEPLOY_PLUGINS_DIR .)
            qt_deploy_runtime_dependencies(
                EXECUTABLE \"$<TARGET_FILE_NAME:${Launcher_Name}>\"
                BIN_DIR .
                LIB_DIR .
                PLUGINS_DIR .
                GENERATE_QT_CONF
                NO_TRANSLATIONS
                DEPLOY_TOOL_OPTIONS ${_deploy_tool_options}
            )
        "
    )
    install(SCRIPT "${_polymc_deploy_script}" COMPONENT Runtime)
elseif(APPLE)
    install(DIRECTORY "${MACOSX_SPARKLE_DIR}/Sparkle.framework"
        DESTINATION "${FRAMEWORK_DEST_DIR}" USE_SOURCE_PERMISSIONS)
    qt6_generate_deploy_script(
        TARGET ${Launcher_Name}
        OUTPUT_SCRIPT _polymc_deploy_script
        CONTENT "
            qt_deploy_runtime_dependencies(
                EXECUTABLE \"$<TARGET_FILE_NAME:${Launcher_Name}>.app\"
                NO_TRANSLATIONS
                NO_APP_STORE_COMPLIANCE
            )
        "
    )
    install(SCRIPT "${_polymc_deploy_script}" COMPONENT Runtime)
endif()
