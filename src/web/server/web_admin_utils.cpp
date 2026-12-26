#include "src/web/server/web_admin_utils.h"
#include "src/web/server/web_background_send.h"
#include "src/core/text/title_text.h"
#include <WiFi.h>
#include <esp_heap_caps.h>
#include <string.h>
#include <algorithm>
#include <utility>
#include <vector>
#include <ctype.h>

void appendTileTitleHtml(String& out, const String& value) {
  const std::string title = hometiles_title::normalize(value.c_str());
  out += "<span class=\"tile-title-lines\">";
  size_t start = 0;
  do {
    const size_t end = title.find('\n', start);
    out += "<span class=\"tile-title-line\">";
    appendHtmlEscaped(out, String(title.substr(start, end - start).c_str()));
    out += "</span>";
    if (end == std::string::npos) break;
    start = end + 1;
  } while (start <= title.size());
  out += "</span>";
}

void copyToBuffer(char* dest, size_t max_len, const String& value) {
  if (!dest || !max_len) return;
  size_t copy_len = std::min(value.length(), max_len - 1);
  memcpy(dest, value.c_str(), copy_len);
  dest[copy_len] = '\0';
}

void appendHtmlEscaped(String& out, const String& value) {
  EscapedText text(out);
  for (const char *c = value.c_str(), *end = c + value.length(); c < end; ++c) {
    switch (*c) {
      case '&': text.add("&amp;", 5); break;
      case '<': text.add("&lt;", 4); break;
      case '>': text.add("&gt;", 4); break;
      case '"': text.add("&quot;", 6); break;
      default: text.add(*c); break;
    }
  }
}

void appendEntityPickerField(String& out, const String& tab_id, const char* field,
                             const char* label, const char* list, const char* empty_label) {
  out += "<label for=\"";
  out += tab_id;
  out += "_";
  out += field;
  out += "_picker\">";
  appendHtmlEscaped(out, label);
  out += "</label><input type=\"hidden\" id=\"";
  out += tab_id;
  out += "_";
  out += field;
  out += "\" data-entity-picker=\"";
  out += list;
  if (empty_label && empty_label[0]) {
    out += "\" data-entity-empty=\"";
    appendHtmlEscaped(out, empty_label);
  }
  out += "\">";
}

void appendEntityPickerField(String& out, const String& tab_id, const char* field,
                             const char* label, const char* list) {
  appendEntityPickerField(out, tab_id, field, label, list, nullptr);
}

String humanizeIdentifier(const String& raw, bool strip_domain) {
  if (!raw.length()) return String("--");
  String text = raw;
  if (strip_domain) {
    int dot = text.indexOf('.');
    if (dot >= 0) text = text.substring(dot + 1);
  }
  text.replace('_', ' ');
  bool new_word = true;
  for (size_t i = 0; i < text.length(); ++i) {
    char c = text.charAt(i);
    if (isalpha(static_cast<unsigned char>(c))) {
      char mapped = new_word ? toupper(static_cast<unsigned char>(c))
                             : tolower(static_cast<unsigned char>(c));
      text.setCharAt(i, mapped);
      new_word = false;
    } else {
      new_word = (c == ' ' || c == '-' || c == '/');
    }
  }
  text.trim();
  return text.length() ? text : raw;
}

std::vector<String> parseSensorList(const String& raw) {
  std::vector<String> out;
  int start = 0;
  while (start < raw.length()) {
    int end = raw.indexOf('\n', start);
    if (end < 0) end = raw.length();
    String line = raw.substring(start, end);
    line.trim();
    if (line.length()) out.push_back(line);
    start = end + 1;
  }
  return out;
}

std::vector<SceneOption> parseSceneList(const String& raw) {
  std::vector<SceneOption> out;
  int start = 0;
  while (start < raw.length()) {
    int end = raw.indexOf('\n', start);
    if (end < 0) end = raw.length();
    String line = raw.substring(start, end);
    int eq = line.indexOf('=');
    if (eq > 0) {
      SceneOption opt;
      opt.alias = line.substring(0, eq);
      opt.alias.trim();
      opt.alias.toLowerCase();
      opt.entity = line.substring(eq + 1);
      opt.entity.trim();
      if (opt.alias.length() && opt.entity.length()) {
        out.push_back(opt);
      }
    }
    start = end + 1;
  }
  return out;
}

String normalizeSensorSelection(const String& selection,
                                const std::vector<String>& options) {
  String trimmed = selection;
  trimmed.trim();
  for (const auto& opt : options) {
    if (opt.equalsIgnoreCase(trimmed)) {
      return opt;
    }
  }
  return "";
}

String normalizeSceneSelection(const String& selection,
                               const std::vector<SceneOption>& options) {
  String trimmed = selection;
  trimmed.trim();
  trimmed.toLowerCase();
  for (const auto& opt : options) {
    if (opt.alias == trimmed) {
      return opt.alias;
    }
  }
  return "";
}

String lookupKeyValue(const String& text, const String& key) {
  if (!key.length()) return "";
  int start = 0;
  while (start < text.length()) {
    int end = text.indexOf('\n', start);
    if (end < 0) end = text.length();
    String line = text.substring(start, end);
    int eq = line.indexOf('=');
    if (eq > 0) {
      String lhs = line.substring(0, eq);
      lhs.trim();
      if (lhs.equalsIgnoreCase(key)) {
        String rhs = line.substring(eq + 1);
        rhs.trim();
        return rhs;
      }
    }
    start = end + 1;
  }
  return "";
}

namespace {

// With the length in the header the WebServer writes a piece as it is.
// Without it (chunked transfer) every piece went out as three packets: its
// length, a copy of the piece and a line end.
void sendHead(WebServer& server, int code, const char* content_type, size_t length) {
  server.sendHeader("Connection", "close");
  server.setContentLength(length);
  server.send(code, content_type, "");
}

// Below this the packing gains nothing a person would notice.
constexpr size_t kPackFromBytes = 8U * 1024U;

// Every browser takes gzip (admin.js is stored that way). `?nogzip=1` behind the
// address asks for the page as it is, should packing ever go wrong.
bool wantsPacked(WebServer& server) {
  return server.header("Accept-Encoding").indexOf("gzip") >= 0 && !server.hasArg("nogzip");
}

// The length of a packed answer is known only at its end. For HTTP/1.1 the
// WebServer announces chunks then, and would end them itself when the handler
// returns; the task writes them and their end instead.
struct ChunkedAnswer : WebServer {
  static bool takeOver(WebServer& server) {
    bool& chunked = server.*(&ChunkedAnswer::_chunked);
    const bool announced = chunked;
    chunked = false;
    return announced;
  }
};

void sendPieces(WebServer& server, const char* data, size_t len, size_t chunk_size) {
  WebSendPacer pacer;
  for (size_t offset = 0; offset < len; offset += chunk_size) {
    const size_t length = std::min(chunk_size, len - offset);
    server.sendContent(data + offset, length);
    delay(2);
    yield();
    pacer.wait(offset + length);
  }
}

}  // namespace

void sendChunkedResponse(WebServer& server,
                         int code,
                         const char* content_type,
                         const String& body,
                         size_t chunk_size) {
  if (chunk_size < 256) chunk_size = 256;
  if (body.length() <= chunk_size) {
    server.send(code, content_type, body);
    return;
  }

  sendHead(server, code, content_type, body.length());
  sendPieces(server, body.c_str(), body.length(), chunk_size);
}

void sendBesideDisplay(WebServer& server, int code, const char* content_type, String&& body) {
  if (body.length() <= kWebSendPieceBytes) {
    server.send(code, content_type, body);
    return;
  }
  // A picture is packed already; the Bridge takes the bytes as they are
  // (AdminHttpServer::answer, no connection).
  const bool packs = body.length() >= kPackFromBytes && strncmp(content_type, "image/", 6) != 0 &&
                     server.client().fd() >= 0 && wantsPacked(server);
  if (packs && web_background_send::take_packed(std::move(body))) {
    server.sendHeader("Content-Encoding", "gzip");
    server.setContentLength(CONTENT_LENGTH_UNKNOWN);
    server.send(code, content_type, "");
    web_background_send::go_packed(server.client(), ChunkedAnswer::takeOver(server));
    return;
  }
  sendHead(server, code, content_type, body.length());
  if (web_background_send::start(server.client(), std::move(body))) return;
  sendPieces(server, body.c_str(), body.length(), kWebSendPieceBytes);
}

void sendFlashBesideDisplay(WebServer& server, const char* content_type, const uint8_t* data, size_t size) {
  sendHead(server, 200, content_type, size);
  if (web_background_send::start(server.client(), data, size)) return;
  sendPieces(server, reinterpret_cast<const char*>(data), size, kWebSendPieceBytes);
}

namespace {
uint32_t g_paced_send_ms = 0;
uint32_t g_storage_ms = 0;
}  // namespace

WebSendPacer::WebSendPacer()
    : start_free_(heap_caps_get_free_size(MALLOC_CAP_INTERNAL)), lowest_free_(start_free_), started_ms_(millis()) {}

uint32_t WebSendPacer::takeSendMs() {
  const uint32_t ms = g_paced_send_ms;
  g_paced_send_ms = 0;
  return ms;
}

void WebSendPacer::addStorageMs(uint32_t ms) { g_storage_ms += ms; }

uint32_t WebSendPacer::takeStorageMs() {
  const uint32_t ms = g_storage_ms;
  g_storage_ms = 0;
  return ms;
}

void WebSendPacer::wait(size_t sent_bytes) {
  // At most 200 ms per chunk. Per response: until it has taken 2 s longer
  // than the slowest pace needs for the bytes written so far. A slow link
  // gets the time it had with the fixed 512-byte pauses, and a stalled one
  // still finishes the response.
  constexpr uint32_t kChunkWaitMs = 200;
  constexpr uint32_t kResponseWaitMs = 2000;
  const uint32_t allowed_ms = kResponseWaitMs + static_cast<uint32_t>(sent_bytes / kSlowestBytesPerMs);
  const uint32_t started = millis();
  for (;;) {
    const uint32_t free_now = heap_caps_get_free_size(MALLOC_CAP_INTERNAL);
    if (free_now < lowest_free_) lowest_free_ = free_now;
    if (free_now + kInFlightBytes >= start_free_) break;
    const uint32_t now = millis();
    if (now - started >= kChunkWaitMs || now - started_ms_ >= allowed_ms) break;
    delay(2);
  }
  waited_ms_ += millis() - started;
}

WebSendPacer::~WebSendPacer() {
  g_paced_send_ms += millis() - started_ms_;
  if (waited_ms_ < 10) return;
  Serial.printf("[WebAdmin] Response paced for the network: waited %lu ms, internal free %u -> %u KB\n",
                static_cast<unsigned long>(waited_ms_), static_cast<unsigned>(start_free_ / 1024),
                static_cast<unsigned>(lowest_free_ / 1024));
}
