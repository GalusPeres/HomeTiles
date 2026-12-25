#ifndef WEB_ADMIN_UTILS_H
#define WEB_ADMIN_UTILS_H

#include <Arduino.h>
#include <WebServer.h>
#include <vector>

// Structure for scene options (alias and entity)
struct SceneOption {
  String alias;
  String entity;
};

// Utility functions for web admin operations

// Safely copy a String to a char buffer with null termination
void copyToBuffer(char* dest, size_t max_len, const String& value);

// Collects escaped text and hands it to `out` in parts: a String grows and
// copies with every single character added to it, and a folder's page is
// 240 KB of them, twice.
class EscapedText {
 public:
  explicit EscapedText(String& out) : out_(out) {}
  ~EscapedText() { flush(); }
  void add(char c) {
    if (used_ == sizeof(part_)) flush();
    part_[used_++] = c;
  }
  void add(const char* text, size_t length) {
    while (length--) add(*text++);
  }

 private:
  void flush() {
    if (used_) out_.concat(part_, static_cast<unsigned int>(used_));
    used_ = 0;
  }
  String& out_;
  char part_[256];
  size_t used_ = 0;
};

// Append HTML-escaped version of value to out
void appendHtmlEscaped(String& out, const String& value);
void appendTileTitleHtml(String& out, const String& value);

// Entity field of a tile type. The value lives in a hidden input with the
// usual field id, so loading, saving, drafts and previews keep reading it;
// the shared Web Admin entity picker (tiles/entity-picker.js) draws the
// control and lists the entities of `list` from /api/entity_options.
void appendEntityPickerField(String& out, const String& tab_id, const char* field,
                             const char* label, const char* list);
// An optional entity: `empty_label` says what an empty field means, shown in
// place of the generic "choose" text.
void appendEntityPickerField(String& out, const String& tab_id, const char* field,
                             const char* label, const char* list, const char* empty_label);

// Convert identifier to human-readable format (e.g., "sensor.temp" -> "Sensor Temp")
String humanizeIdentifier(const String& raw, bool strip_domain);

// Parse newline-separated sensor list
std::vector<String> parseSensorList(const String& raw);

// Parse scene list with alias=entity format
std::vector<SceneOption> parseSceneList(const String& raw);

// Normalize sensor selection against available options
String normalizeSensorSelection(const String& selection,
                                const std::vector<String>& options);

// Normalize scene selection against available options
String normalizeSceneSelection(const String& selection,
                               const std::vector<SceneOption>& options);

// Lookup key-value pair in text (key=value format, one per line)
String lookupKeyValue(const String& text, const String& key);

// Bytes of a large Web Admin response written to the socket at a time, with
// a 2 ms pause after each write. Until b688 this was 512 bytes, which capped
// every response at 256 KB/s whatever the network could take: the page (about
// 600 KB) held the loop for 2.3 s and a folder (about 240 KB) for 0.9 s on a
// V2 whose link had to wait 32 ms in all. The same link carries the built-in
// camera's upload in 8 KB writes. WebSendPacer below slows a response down
// when the network cannot keep up.
constexpr size_t kWebSendPieceBytes = 4096;

// Send larger WebUI payloads in pieces instead of one large server.send()
// call. The length goes into the header, so every piece is one socket write
// straight from the body.
void sendChunkedResponse(WebServer& server,
                         int code,
                         const char* content_type,
                         const String& body,
                         size_t chunk_size = kWebSendPieceBytes);

// The same for the Web Admin's large answers: the body leaves beside the
// display (web_background_send.h), the loop goes on at once. Written here
// like above when there is no room for it.
void sendBesideDisplay(WebServer& server, int code, const char* content_type, String&& body);
// A file in flash, its headers already set with sendHeader().
void sendFlashBesideDisplay(WebServer& server, const char* content_type, const uint8_t* data, size_t size);

// lwIP keeps a socket's unsent and unacknowledged data in internal RAM, up to
// 64 KB per socket (CONFIG_LWIP_TCP_SND_BUF_DEFAULT; the Arduino libraries do
// not move lwIP buffers to PSRAM). A large response written faster than Wi-Fi
// sends it took the internal heap from 92 to 14 KB (V2 b598, the Web Admin's
// /api/tiles; 183 -> 57 KB for the page in b597) and the panel flashed blue
// for a moment. Between the chunks of a response, wait() pauses while the
// response holds more than kInFlightBytes of internal RAM, so the network
// drains first. A response that had to wait logs it once, in English.
class WebSendPacer {
 public:
  static constexpr uint32_t kInFlightBytes = 24U * 1024U;
  // The slowest a response is paced: the 512 bytes every 2 ms every response
  // was held to until b688. A network slower than that got 2 s on top to
  // drain, and still gets exactly that.
  static constexpr uint32_t kSlowestBytesPerMs = 256;
  WebSendPacer();
  ~WebSendPacer();
  // sent_bytes: how much of the response is written so far.
  void wait(size_t sent_bytes);
  // Milliseconds paced responses took to send since the last call: the slow
  // request log splits a request into building its answer and sending it.
  static uint32_t takeSendMs();
  // The same for reading a folder's tiles from storage.
  static void addStorageMs(uint32_t ms);
  static uint32_t takeStorageMs();

 private:
  uint32_t start_free_;
  uint32_t lowest_free_;
  uint32_t waited_ms_ = 0;
  uint32_t started_ms_;
};

#endif // WEB_ADMIN_UTILS_H
