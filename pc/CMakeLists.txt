cmake_minimum_required(VERSION 3.25)
project(HomeTilesPC C CXX)

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 23)
set(CMAKE_CXX_EXTENSIONS ON)
if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE RelWithDebInfo)
endif()

# One program per screen size: the shared code fixes its grid and fonts at
# compile time.
set(HOMETILES_WIDTH 1280 CACHE STRING "Screen width")
set(HOMETILES_HEIGHT 800 CACHE STRING "Screen height")

set(HT ${CMAKE_SOURCE_DIR}/hometiles)
set(ARD ${CMAKE_SOURCE_DIR}/third_party/arduino-esp32)
set(GEN ${CMAKE_BINARY_DIR}/generated)

# These lie in HomeTiles' root folder, where their own includes would find
# HomeTiles' device selection before this port's.
configure_file(${HT}/lv_conf.h ${GEN}/lv_conf.h COPYONLY)
configure_file(${HT}/lvgl_psram_alloc.h ${GEN}/lvgl_psram_alloc.h COPYONLY)
configure_file(${HT}/lvgl_psram_alloc.cpp ${GEN}/lvgl_psram_alloc.cpp COPYONLY)
if(EMSCRIPTEN)
  # A web page is there at once: the browser build keeps the boot splash only
  # as long as the start takes, without the panels' minimum of 2.5 s.
  file(READ ${HT}/HomeTiles.ino SKETCH)
  set(SPLASH_WAIT "static constexpr uint32_t kBootSplashMinVisibleMs = 2500;")
  string(FIND "${SKETCH}" "${SPLASH_WAIT}" AT)
  if(AT EQUAL -1)
    message(FATAL_ERROR "HomeTiles.ino: the boot splash minimum is gone or changed (${SPLASH_WAIT})")
  endif()
  string(REPLACE "${SPLASH_WAIT}" "static constexpr uint32_t kBootSplashMinVisibleMs = 0;" SKETCH "${SKETCH}")
  # Written beside and copied, so an unchanged sketch keeps its object.
  file(WRITE ${GEN}/HomeTiles.ino.web "${SKETCH}")
  configure_file(${GEN}/HomeTiles.ino.web ${GEN}/HomeTiles.ino.cpp COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HT}/HomeTiles.ino)
else()
  configure_file(${HT}/HomeTiles.ino ${GEN}/HomeTiles.ino.cpp COPYONLY)
endif()

# Every HomeTiles source except the boards, so new files come along by
# themselves. platform/replaced.txt names the few this port replaces.
file(GLOB_RECURSE HT_SOURCES CONFIGURE_DEPENDS ${HT}/src/*.cpp ${HT}/src/*.c)
list(FILTER HT_SOURCES EXCLUDE REGEX "/src/devices/")
list(APPEND HT_SOURCES ${HT}/src/devices/device.cpp)
file(STRINGS platform/replaced.txt REPLACED REGEX "^[^#]")
foreach(file ${REPLACED})
  if(NOT EXISTS ${HT}/${file})
    message(FATAL_ERROR "platform/replaced.txt: ${file} is gone from HomeTiles")
  endif()
  list(REMOVE_ITEM HT_SOURCES ${HT}/${file})
endforeach()

if(EMSCRIPTEN)
  # After it linked, a panel waits 3 s before it subscribes and 8 s before
  # it asks for graphs and energy, so the start's rush of retained messages
  # passes the ESP32's memory first; on Wi-Fi a P4 also spaces its subscribes
  # 50 ms apart for the Wi-Fi chip's buffers. A page has no such limits, and
  # its tiles showed "--" and empty graphs for seconds: the browser build
  # compiles a copy with no waits. The build stops when one of the lines
  # changed in HomeTiles.
  set(WAITS_FILE src/network/network_manager.cpp)
  file(READ ${HT}/${WAITS_FILE} SOURCE)
  foreach(wait "kMqttPostConnectQuietMs = 3000" "kMqttStormWindowMs = 8000" "kMqttSdioControlQuietMs = 50")
    set(line "static constexpr uint32_t ${wait};")
    string(FIND "${SOURCE}" "${line}" AT)
    if(AT EQUAL -1)
      message(FATAL_ERROR "${WAITS_FILE}: a wait after linking is gone or changed (${line})")
    endif()
    string(REGEX REPLACE "= [0-9]+;$" "= 0;" none "${line}")
    string(REPLACE "${line}" "${none}" SOURCE "${SOURCE}")
  endforeach()
  file(WRITE ${GEN}/web/network_manager.cpp.web "${SOURCE}")
  configure_file(${GEN}/web/network_manager.cpp.web ${GEN}/web/network_manager.cpp COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HT}/${WAITS_FILE})
  list(REMOVE_ITEM HT_SOURCES ${HT}/${WAITS_FILE})
  list(APPEND HT_SOURCES ${GEN}/web/network_manager.cpp)
endif()

if(EMSCRIPTEN)
  # The pages beside the shown one are prepared while nobody touches the
  # panel, 3 s after a start or a change and 250 ms apart, so an ESP32 stays
  # quick: 50 ms and more a page. In a browser it is 5 ms, and until a page is
  # prepared it cannot follow the finger, so a visitor's first swipe turned the
  # page at once. The browser build compiles a copy that begins right away. It
  # stops when one of the lines changed in HomeTiles.
  set(PAGES_FILE src/ui/tabs/tiles/tab_tiles_unified.cpp)
  file(READ ${HT}/${PAGES_FILE} SOURCE)
  foreach(wait "kNavigationPreloadIdleMs = 750" "kNavigationPreloadInitialDelayMs = 3000" "kNavigationPreloadStepGapMs = 250" "kNavigationPreloadAfterEditMs = 5000")
    set(line "static constexpr uint32_t ${wait};")
    string(FIND "${SOURCE}" "${line}" AT)
    if(AT EQUAL -1)
      message(FATAL_ERROR "${PAGES_FILE}: a wait before a page is prepared is gone or changed (${line})")
    endif()
    # Not under a finger that is still down, and not two pages in one pass.
    string(REGEX REPLACE "= [0-9]+;$" "= 30;" none "${line}")
    string(REPLACE "${line}" "${none}" SOURCE "${SOURCE}")
  endforeach()
  file(WRITE ${GEN}/web/tab_tiles_unified.cpp.web "${SOURCE}")
  configure_file(${GEN}/web/tab_tiles_unified.cpp.web ${GEN}/web/tab_tiles_unified.cpp COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HT}/${PAGES_FILE})
  list(REMOVE_ITEM HT_SOURCES ${HT}/${PAGES_FILE})
  list(APPEND HT_SOURCES ${GEN}/web/tab_tiles_unified.cpp)
endif()

if(EMSCRIPTEN)
  # The View targets (Home Assistant's View select, the docs page's two
  # panels in web/doku.js). A panel publishes its list of views a page every
  # 250 ms, one per 100 ms pass, so its start does not flood the ESP32's link,
  # and takes no View command before the list is complete: a browser panel
  # with 19 folders showed its first view after 6 s. The browser build
  # compiles a copy that publishes the whole list at once. The copy also ends
  # with platform/web/view_docs.inc: a panel can leave its popups to a second
  # one. The build stops when one of the lines changed in HomeTiles.
  set(VIEW_FILE src/ui/navigation/view_navigation.cpp)
  file(READ ${HT}/${VIEW_FILE} SOURCE)
  file(READ platform/web/view_docs.inc VIEW_DOCS)
  set(VIEW_OLD_1 "|| now - last_catalog_ms < 250) return;")
  set(VIEW_NEW_1 ") return;")
  set(VIEW_OLD_2 "  serviceCatalog(now);")
  set(VIEW_NEW_2 "  serviceCatalog(now); for (size_t more = 0; more < kMaxFolders && !catalog_complete; ++more) serviceCatalog(now);")
  set(VIEW_OLD_3 "void viewNavigationPopupShown(lv_obj_t* card, const char* entity) {")
  set(VIEW_NEW_3 "static void webPopupElsewhere();\nstatic void popupShownHere(lv_obj_t* card, const char* entity);\nvoid viewNavigationPopupShown(lv_obj_t* card, const char* entity) { popupShownHere(card, entity); webPopupElsewhere(); }\nstatic void popupShownHere(lv_obj_t* card, const char* entity) {")
  # Its View service runs every 100 ms; in a page that is a visible wait
  # between a View command and the folder it opens.
  set(VIEW_OLD_4 "  if (now - last_service < 100) return;")
  set(VIEW_NEW_4 "")
  # A view in another folder opens by way of Home, folder by folder, so every
  # PIN on the way is asked for: between two folders of Home the page showed
  # Home for a moment. The copy goes straight to the first folder with a PIN,
  # or to the target.
  set(VIEW_OLD_5 "    if (path[i] == current) return i + 1;")
  set(VIEW_NEW_5 "    if (path[i] == current) return i + 1;\n  }\n  for (size_t direct = 0; ; ++direct) {\n    if (direct + 1 >= path.size() || tileConfig.isFolderPinEnabled(path[direct])) return direct;")
  foreach(n 1 2 3 4 5)
    string(FIND "${SOURCE}" "${VIEW_OLD_${n}}" AT)
    if(AT EQUAL -1)
      message(FATAL_ERROR "${VIEW_FILE}: a line the browser build replaces is gone or changed (${VIEW_OLD_${n}})")
    endif()
    string(REPLACE "${VIEW_OLD_${n}}" "${VIEW_NEW_${n}}" SOURCE "${SOURCE}")
  endforeach()
  string(APPEND SOURCE "${VIEW_DOCS}")
  file(WRITE ${GEN}/web/view_navigation.cpp.web "${SOURCE}")
  configure_file(${GEN}/web/view_navigation.cpp.web ${GEN}/web/view_navigation.cpp COPYONLY)
  set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS ${HT}/${VIEW_FILE} ${CMAKE_SOURCE_DIR}/platform/web/view_docs.inc)
  list(REMOVE_ITEM HT_SOURCES ${HT}/${VIEW_FILE})
  list(APPEND HT_SOURCES ${GEN}/web/view_navigation.cpp)
endif()

file(GLOB PLATFORM_SOURCES CONFIGURE_DEPENDS platform/src/*.cpp)
if(EMSCRIPTEN)
  # The browser build (tools/build-web.sh): the picture goes to a web page, so
  # the screen, VNC and the Raspberry Pi's video block stay out.
  list(FILTER PLATFORM_SOURCES EXCLUDE REGEX "/(output_drm|output_vnc|jpeg|jpeg_hardware)\\.cpp$")
  file(GLOB WEB_SOURCES CONFIGURE_DEPENDS platform/web/*.cpp)
  list(APPEND PLATFORM_SOURCES ${WEB_SOURCES})
endif()
if(WIN32)
  # The Windows program (tools/build-windows.sh): a window instead of the
  # screen or VNC (platform/desktop), Windows' sockets, folders and clock behind
  # the POSIX names the rest uses (platform/windows).
  list(FILTER PLATFORM_SOURCES EXCLUDE REGEX "/(output_drm|output_vnc|jpeg_hardware|main)\\.cpp$")
  file(GLOB WINDOWS_SOURCES CONFIGURE_DEPENDS platform/windows/*.cpp platform/desktop/*.cpp)
  list(APPEND PLATFORM_SOURCES ${WINDOWS_SOURCES})
  set(HT_WINDOWS_DIR ${CMAKE_SOURCE_DIR}/platform/windows)
  set(HT_ICON ${HOMETILES_WIN_DEPS}/hometiles.ico)
  configure_file(platform/windows/hometiles.rc.in ${GEN}/hometiles.rc @ONLY)
  set(WINDOWS_RESOURCES ${GEN}/hometiles.rc)
  # HomeTiles.exe, which asks for the screen size (platform/windows/launcher).
  add_executable(launcher WIN32 platform/windows/launcher/launcher.cpp ${GEN}/hometiles.rc)
  target_compile_definitions(launcher PRIVATE UNICODE _UNICODE _WIN32_WINNT=0x0A00)
  target_link_options(launcher PRIVATE -static -municode)
  target_link_libraries(launcher PRIVATE comctl32)
endif()
file(GLOB_RECURSE ARDUINO_SOURCES CONFIGURE_DEPENDS ${ARD}/*.cpp ${ARD}/*.c)
file(GLOB_RECURSE LVGL_SOURCES third_party/lvgl/src/*.c)

if(EMSCRIPTEN)
  # mbedTLS as tools/build-web.sh built it for the browser.
  set(HOMETILES_MBEDTLS "" CACHE PATH "Installed mbedTLS for the browser build")
  add_library(deps INTERFACE)
  target_include_directories(deps INTERFACE ${HOMETILES_MBEDTLS}/include)
  file(GLOB MBEDTLS_LIBS ${HOMETILES_MBEDTLS}/lib/*.a)
  # A second copy of libtfpsacrypto under the old name.
  list(FILTER MBEDTLS_LIBS EXCLUDE REGEX "/libmbedcrypto\\.a$")
  if(NOT MBEDTLS_LIBS)
    message(FATAL_ERROR "HOMETILES_MBEDTLS: no libraries in ${HOMETILES_MBEDTLS}/lib")
  endif()
  target_link_libraries(deps INTERFACE ${MBEDTLS_LIBS} ${MBEDTLS_LIBS})
  # Threads share the memory, so every object is built for that.
  add_compile_options(-pthread)
  add_link_options(-pthread)
  set(CMAKE_EXECUTABLE_SUFFIX ".js")
elseif(WIN32)
  # Built for Windows by tools/build-windows.sh into HOMETILES_WIN_DEPS.
  find_package(SDL3 CONFIG REQUIRED)
  add_library(deps INTERFACE)
  target_include_directories(deps INTERFACE ${HOMETILES_WIN_DEPS}/include)
  file(GLOB MBEDTLS_LIBS ${HOMETILES_WIN_DEPS}/lib/libmbed*.a ${HOMETILES_WIN_DEPS}/lib/libtfpsacrypto.a)
  list(FILTER MBEDTLS_LIBS EXCLUDE REGEX "/libmbedcrypto\\.a$")
  target_link_libraries(deps INTERFACE SDL3::SDL3-static ${MBEDTLS_LIBS} ${MBEDTLS_LIBS}
    ${HOMETILES_WIN_DEPS}/lib/libjpeg.a ws2_32 iphlpapi bcrypt winmm shell32)
else()
  find_package(PkgConfig REQUIRED)
  pkg_check_modules(LIBS REQUIRED IMPORTED_TARGET mbedtls mbedx509 mbedcrypto libvncserver libjpeg libdrm libinput libudev)
  add_library(deps INTERFACE)
  target_link_libraries(deps INTERFACE PkgConfig::LIBS)
endif()
find_package(Threads REQUIRED)

add_library(flags INTERFACE)
target_include_directories(flags INTERFACE
  ${GEN} platform/overlay platform/include ${HT}
  ${ARD}/core ${ARD}/FS ${ARD}/WebServer ${ARD}/Network ${ARD}/Preferences ${ARD}/Hash
  ${ARD}/HTTPClient ${ARD}/NetworkClientSecure
  third_party/lvgl third_party/lvgl/src third_party/ArduinoJson/src third_party/http_parser)
target_compile_definitions(flags INTERFACE
  # Arduino Strings longer than 64 KB, like the boards with PSRAM.
  BOARD_HAS_PSRAM=1
  LV_CONF_INCLUDE_SIMPLE HOMETILES_CI_TARGET DEVICE_LINUX=1 ARDUINO=10819 ESP32=1 ARDUINO_ARCH_ESP32=1
  HOMETILES_LINUX_WIDTH=${HOMETILES_WIDTH} HOMETILES_LINUX_HEIGHT=${HOMETILES_HEIGHT})
# lv_conf.h names IRAM_ATTR; the ESP32 build gets it from its own headers.
target_compile_options(flags INTERFACE -include esp_attr.h -fno-strict-aliasing)
if(WIN32)
  # POSIX headers for Windows first; ht_win_compat.h goes into every file.
  target_include_directories(flags BEFORE INTERFACE platform/windows/include)
  # SHELL: keeps the pair together; CMake drops a second bare -include.
  target_compile_options(flags BEFORE INTERFACE "SHELL:-include ht_win_compat.h")
  target_compile_definitions(flags INTERFACE HOMETILES_DESKTOP=1 _WIN32_WINNT=0x0A00 WINVER=0x0A00)
endif()

add_library(lvgl OBJECT ${LVGL_SOURCES})
target_link_libraries(lvgl PUBLIC flags)
target_compile_options(lvgl PRIVATE -w)

add_executable(hometiles ${HT_SOURCES} ${PLATFORM_SOURCES} ${ARDUINO_SOURCES}
  ${GEN}/HomeTiles.ino.cpp ${GEN}/lvgl_psram_alloc.cpp ${WINDOWS_RESOURCES})
target_link_libraries(hometiles PRIVATE flags lvgl deps Threads::Threads)
if(EMSCRIPTEN)
  # main() and every task run in workers; the page itself stays free to draw.
  target_link_options(hometiles PRIVATE
    -sPROXY_TO_PTHREAD=1 -sPTHREAD_POOL_SIZE=8 -sINITIAL_MEMORY=134217728
    -sSTACK_SIZE=4194304 -sDEFAULT_PTHREAD_STACK_SIZE=2097152
    -sEXIT_RUNTIME=0 -sFORCE_FILESYSTEM=1 -sENVIRONMENT=web,worker
    -sEXPORTED_FUNCTIONS=_main,_malloc,_free
    -sEXPORTED_RUNTIME_METHODS=HEAPU8,HEAP32,FS,ENV,IDBFS,UTF8ToString,stringToNewUTF8
    -lidbfs.js
    # Every socket ends at the page (platform/web/sockets_web.cpp).
    -Wl,--wrap=socket,--wrap=connect,--wrap=bind,--wrap=listen,--wrap=accept,--wrap=accept4
    -Wl,--wrap=send,--wrap=sendto,--wrap=recv,--wrap=recvfrom,--wrap=read,--wrap=write
    -Wl,--wrap=close,--wrap=shutdown,--wrap=setsockopt,--wrap=getsockopt
    -Wl,--wrap=getpeername,--wrap=getsockname,--wrap=fcntl,--wrap=ioctl,--wrap=select,--wrap=poll)
endif()
target_link_options(hometiles PRIVATE -Wl,--wrap=mbedtls_ssl_read)  # platform/src/tls.cpp
# Every build of HomeTiles links the short answers for LVGL's busiest functions
# (src/core/display/lvgl_fast_paths.cpp and its neighbours). The names come from
# HomeTiles' own build script, so a new one follows by itself.
file(READ ${HT}/tools/build-firmware-local.ps1 BUILD_SCRIPT)
string(REGEX MATCH "lvglFunction in @\\(([^)]*)\\)" none "${BUILD_SCRIPT}")
string(REGEX MATCHALL "lv_[a-z0-9_]+" LVGL_WRAPS "${CMAKE_MATCH_1}")
list(LENGTH LVGL_WRAPS LVGL_WRAP_COUNT)
if(LVGL_WRAP_COUNT LESS 10)
  message(FATAL_ERROR "tools/build-firmware-local.ps1: the list of wrapped LVGL functions is gone or changed")
endif()
foreach(name ${LVGL_WRAPS})
  target_link_options(hometiles PRIVATE -Wl,--wrap=${name})
endforeach()
if(NOT EMSCRIPTEN AND NOT WIN32)
  # Folders list without "." and "..", like the ESP32's (platform/src/libc_extra.cpp).
  target_link_options(hometiles PRIVATE -Wl,--wrap=readdir)
endif()
if(WIN32)
  # One file without DLLs beside it; a window, no console (the log is a file).
  target_link_options(hometiles PRIVATE -static -mwindows)
endif()
set_source_files_properties(${HT_SOURCES} ${ARDUINO_SOURCES} ${GEN}/HomeTiles.ino.cpp PROPERTIES COMPILE_OPTIONS "-w")
# The MP3 decoder in plain C instead of the chips' assembly.
file(GLOB HELIX_SOURCES CONFIGURE_DEPENDS ${HT}/src/audio/helix_mp3/*.c)
set_source_files_properties(${HELIX_SOURCES} PROPERTIES COMPILE_DEFINITIONS HOMETILES_HELIX_PORTABLE_C=1)
set_source_files_properties(${PLATFORM_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall")
# A state between two releases carries the test build's name (firmware_version.h).
option(HOMETILES_TEST_BUILD "Name this build after HomeTiles' test build" OFF)
if(HOMETILES_TEST_BUILD)
  target_compile_definitions(flags INTERFACE HOMETILES_TEST_BUILD=1)
endif()
# Test builds: tell in the log how long a picture takes to the screen.
option(HOMETILES_MEASURE "Measure at the start" OFF)
if(HOMETILES_MEASURE)
  set_source_files_properties(platform/src/device_linux_panel.cpp PROPERTIES COMPILE_DEFINITIONS HOMETILES_MEASURE=1)
endif()
