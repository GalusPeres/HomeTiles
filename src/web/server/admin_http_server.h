#pragma once

#include <WebServer.h>

#include "src/core/memory/psram_bytes.h"

// The Web Admin's server. Besides browsers it answers requests that come
// another way (handlers/web_admin_remote.cpp: from Home Assistant over the
// direct link): the same handler runs, and what it would write to a browser
// goes into memory. One set of handlers keeps one set of rules.
//
// The loop's task only, between two calls of handleClient().
class AdminHttpServer : public WebServer {
 public:
  explicit AdminHttpServer(int port) : WebServer(port) {}

  // Runs `handler` for this request; `form` is URL encoded like a browser's.
  // `out` gets "<status> <content type>\n" and the answer's bytes.
  template <typename Handler>
  void answer(HTTPMethod method, const char* path, const String& form, PsramBytes& out, Handler handler) {
    out_ = &out;
    head_ = true;
    _currentMethod = method;
    _currentUri = path;
    // HTTP/1.0: an answer of unknown length goes out without chunk marks.
    _currentVersion = 0;
    _chunked = false;
    _contentLength = CONTENT_LENGTH_NOT_SET;
    // Only what a browser sent goes, as before every request of one. The list
    // itself says which headers are kept and is made once: without it the next
    // browser's first header ended in an assert, a restart (Guition S3
    // 2026-12-27; the core's _clearRequestHeaders() deletes the list).
    for (RequestArgument* header = _currentHeaders; header; header = header->next) header->value = String();
    _clearResponseHeaders();
    _parseArguments(form);
    handler();
    _parseArguments(String());
    _clearResponseHeaders();
    _contentLength = CONTENT_LENGTH_NOT_SET;
    _currentUri = String();
    out_ = nullptr;
  }
  // One of several forms that came with the request running now, through the
  // handler of a single one. Its status; `said` gets what it would answer.
  template <typename Handler>
  int part(const String& form, PsramBytes& said, Handler handler) {
    PsramBytes* const whole = out_;
    out_ = &said;
    head_ = true;
    _parseArguments(form);
    handler();
    const int status = responseCode();
    _clearResponseHeaders();
    _contentLength = CONTENT_LENGTH_NOT_SET;
    out_ = whole;
    head_ = true;
    return status;
  }
  // Other arguments for the rest of the request running now.
  void arguments(const String& form) { _parseArguments(form); }
  // The request running now came from Home Assistant.
  bool remote() const { return out_ != nullptr; }

  // Never the browser that is still connected: whoever sends beside the
  // display finds no connection here and writes through the server instead.
  NetworkClient& client() override { return out_ ? none_ : WebServer::client(); }

 protected:
  size_t _currentClientWrite(const char* bytes, size_t length) override {
    if (!out_) return WebServer::_currentClientWrite(bytes, length);
    take(bytes, length);
    return length;
  }
  size_t _currentClientWrite_P(PGM_P bytes, size_t length) override {
    if (!out_) return WebServer::_currentClientWrite_P(bytes, length);
    take(bytes, length);
    return length;
  }

 private:
  // The first write is the HTTP head (WebServer::send).
  void take(const char* bytes, size_t length) {
    if (!head_) {
      out_->append(bytes, length);
      return;
    }
    head_ = false;
    const String type = responseHeader("Content-Type");
    char line[80];
    snprintf(line, sizeof(line), "%d %s\n", responseCode(), type.length() ? type.c_str() : "text/plain");
    out_->append(line, strlen(line));
  }

  PsramBytes* out_ = nullptr;
  bool head_ = false;
  NetworkClient none_;
};
