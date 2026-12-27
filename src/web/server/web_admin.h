#ifndef WEB_ADMIN_H
#define WEB_ADMIN_H

#include <Arduino.h>
#include "src/web/server/admin_http_server.h"
#include "src/core/config/config_manager.h"
#include "src/core/firmware/github_update.h"
#include "src/network/bridge/ha_bridge_config.h"

typedef GithubUpdate::CheckResult (*web_github_check_callback_t)();
typedef void (*web_github_install_callback_t)(const char* tag);

// Web interface for configuration on the connected local network.
//
// Refactored into modular structure:
// - web_admin.cpp/h: Core server class (start/stop/handle)
// - web_admin_utils.cpp/h: Utility functions (parsing, escaping, etc.)
// - web_admin_handlers.cpp: Settings, MQTT and Bridge handlers
// - web_admin_tiles.cpp: Tiles, folders and entity state
// - web_admin_screensaver.cpp: Screensaver configuration and wallpapers
// - web_admin_files.cpp: Icons, file management and file upload state
// - web_admin_ota.cpp: Firmware updates and OTA state
// - web_admin_diagnostics.cpp: Screenshots and diagnostic downloads
// - web_admin_hardware_io.cpp: Local hardware configuration
// - web_admin_html.cpp/h: HTML page generation with tab navigation

class WebAdminServer {
public:
  WebAdminServer();

  // Start the server on the connected network.
  bool start();

  // Stop the server.
  void stop();

  // Call regularly from loop().
  void handle();

  // Report whether the server is running.
  bool isRunning() const { return running; }

  void setGithubUpdateCallbacks(web_github_check_callback_t check_cb,
                                web_github_install_callback_t install_cb);
  void setGithubUpdateInstallFailed(const char* error);

  // Request handlers, implemented in the responsibility modules listed above.
  void handleRoot();
  void handleSaveMQTT();
  void handleSaveBridge();
  void handleBridgeRefresh();
  void handleStatus();
  // GET /api/language: the panel's language, so an open page notices a change
  // made on the display and reloads (issue #73).
  void handleLanguage();
  void handleRestart();
  // POST /api/link: the Bridge's address for the direct link (docs-dev/bridge-link.md).
  void handleLinkSetup();
  void handleLinkInfo();
  void handleGetTiles();
  void handleSaveTiles();
  // Several tiles of one page with one save, for Home Assistant
  // (web_admin_remote.cpp): all of them or none.
  void handleSaveTilesTogether();
  void handleReorderTiles();
  // POST /api/tiles/move: a tile to another place, also on another page.
  void handleMoveTile();
  void handleGetFolders();
  void handleGetFolderTab();
  void handleSaveFolderAccess();
  void handleDeleteFolder();
  void handleGetLayouts();
  void handleSaveLayouts();
  void handleSwitchLayout();
  void handleSavePages();
  void handleGetSensorValues();
  void handleGetEntityOptions();
  void handleGetMdiIcons();
  void handleStartEntitySearch();
  void handleGetEntitySearch();
  void handleGetCameraSources();
  void handleSaveRadarSource();
  void handleGetScreensaver();
  void handleSaveScreensaver();
  void handleGetHardwareIo();
  void handleSaveHardwareIo();
  void handleSaveTileBorders();
  void handleSaveHeadGear();
  void handleSaveHeadSwitch();
  void handleSaveHomeHead();
  void handleGestures();
  // POST /api/home-assistant/setup: whether Home Assistant may change the
  // dashboard (handlers/web_admin_remote.h).
  void handleSaveHaSetup();
  void handleSaveTheme();
  void handleLocalCamera();
  void handleNotifications();
  void handleNotificationAction();
  void handleAudio();
  void handleAudioTest();
  void handleGetScreensaverWallpaper();
  void handleGetSdImages();
  void handleCreateScreenshot();
  void handlePrepareOtaUpload();
  void handleOtaUpdate();
  void handleOtaRawUpdate();
  void handleIconFileDownload();
  void handleIconFileUpload();
  void handleIconFileUploadDone();
  void handleOtaUploadDone();
  void handleStartOtaInstall();
  void handleGetOtaStatus();
  void handleGithubUpdateCheck();
  void handleGithubUpdateInstall();
  void handleGetGithubUpdateStatus();
  void handleFileManagerList();
  void handleFileManagerDownload();
  void handleFileManagerDelete();
  void handleFileManagerRename();
  void handleFileManagerMkdir();
  void handleFileManagerUpload();
  void handleFileManagerUploadDone();
  void handleCoreDumpDownload();
  void handleCoreDumpErase();
  void handleCrashLogDownload();
  void handleSdDiagnosticsDownload();
  void handleAuthChallenge();
  void handleAuthLogin();
  void handleAuthLogout();
  void handleAuthPassword();

  // Optional Web Admin password (web_admin_auth_handlers.cpp). Without a
  // password every check passes. authorizeRequest() sends the 401/403 reply
  // itself; the upload helpers gate chunk callbacks of multipart/raw uploads.
  bool authorizeRequest();
  bool authorizeUploadChunk(bool starting);
  void finishUploadRequest();

  // HTML pages, implemented in web_admin_html.cpp.
  String getAdminPage();
  String getLoginPage();
  String getSuccessPage();
  String getBridgeSuccessPage();
  String getStatusJSON();

  // Public access to server for handler methods
  AdminHttpServer server;

private:
  bool running;
  bool routes_registered;
  web_github_check_callback_t github_check_callback;
  web_github_install_callback_t github_install_callback;
  GithubUpdate::CheckResult last_github_check;
  bool github_check_valid;
  bool github_install_requested;
  String github_install_error;
};

// Shared server instance.
extern WebAdminServer webAdminServer;
bool webAdminOtaInProgress();
void webAdminServiceOta();
void webAdminMarkActivity();
bool webAdminRecentlyActive(uint32_t quiet_ms = 3000);

#endif // WEB_ADMIN_H
