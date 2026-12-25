#include "src/web/server/handlers/web_admin_handler_utils.h"

#include "src/web/server/web_admin_utils.h"

namespace web_admin_handlers {

bool endsWithIgnoreCase(const String& value, const char* suffix) {
  if (!suffix) return false;
  String v = value;
  v.toLowerCase();
  String s = suffix;
  s.toLowerCase();
  return v.endsWith(s);
}

void appendJsonEscaped(String& out, const String& value) {
  EscapedText text(out);
  for (const char *c = value.c_str(), *end = c + value.length(); c < end; ++c) {
    switch (*c) {
      case '"': text.add("\\\"", 2); break;
      case '\\': text.add("\\\\", 2); break;
      case '\n': text.add("\\n", 2); break;
      case '\r': text.add("\\r", 2); break;
      case '\t': text.add("\\t", 2); break;
      default: text.add(*c); break;
    }
  }
}

void sendJsonError(WebServer& server, int code, const String& error) {
  String json = "{\"success\":false,\"error\":\"";
  appendJsonEscaped(json, error);
  json += "\"}";
  server.send(code, "application/json", json);
}

}  // namespace web_admin_handlers
