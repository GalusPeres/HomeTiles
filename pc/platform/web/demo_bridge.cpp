// The demo panel in a web page is paired with a Bridge that lives in the page
// (web/bridge.js). This file is that Bridge's end of the direct link
// (docs-dev/bridge-link.md) and of the command channel
// (docs-dev/command-encryption.md), built from the panel's own code:
// bridge_link_core.h and command_channel_core.h. The page only sees plain
// messages.
//
// ht_web_prepare() runs before setup(): it makes the panel start as a paired
// panel with a Web Admin password, the way a set-up panel starts.
#include <emscripten.h>
#include <Preferences.h>
#include <string.h>

#include <map>
#include <string>
#include <vector>

#include "src/core/security/ht_crypto.h"
#include "src/core/security/secure_random.h"
#include "src/network/link/bridge_link_core.h"
#include "src/network/link/link_config.h"
#include "src/network/secure/command_channel_core.h"
#include "src/web/server/auth/web_admin_auth.h"

extern "C" int ht_web_net_give(int id, const uint8_t* from, int length);
extern "C" void ht_web_net_close(int id);

namespace {

namespace bl = bridge_link;
namespace cc = command_channel;

// Where command_channel.cpp keeps the pairing record (its own constants).
constexpr const char* kPairingNamespace = "tab5_config";
constexpr const char* kPairingKey = "cmd_pairing";
// The page answers the panel's connections to this address (web/bridge.js).
constexpr const char* kBridgeHost = "192.168.1.10";
constexpr uint16_t kBridgePort = 8140;
// The demo's Web Admin password; the page logs in with it by itself.
constexpr const char* kDemoPassword = "demo";
// The panel's settings (config_manager.cpp) and the demo's Wi-Fi network.
constexpr const char* kConfigNamespace = "tab5_config";
constexpr const char* kWifiName = "Home";
constexpr const char* kWifiPassword = "demo-network";
constexpr uint32_t kDemoIterations = web_admin_auth::kMinIterations;

bool load_pairing_key(uint8_t key[cc::kPairKeySize]) {
  Preferences prefs;
  if (!prefs.begin(kPairingNamespace, true)) return false;
  cc::PairingRecord record{};
  const bool read = prefs.getBytesLength(kPairingKey) == sizeof(record) &&
                    prefs.getBytes(kPairingKey, &record, sizeof(record)) == sizeof(record);
  prefs.end();
  const bool ok = read && cc::applyRecord(record, key);
  ht_crypto::secureZero(&record, sizeof(record));
  return ok;
}

bool store_pairing_key(const uint8_t key[cc::kPairKeySize]) {
  Preferences prefs;
  if (!prefs.begin(kPairingNamespace, false)) return false;
  cc::PairingRecord record = cc::makeRecord(key);
  const bool written = prefs.putBytes(kPairingKey, &record, sizeof(record)) == sizeof(record);
  prefs.end();
  ht_crypto::secureZero(&record, sizeof(record));
  return written;
}

// PBKDF2-HMAC-SHA256 with one output block, as the Web Admin's login
// computes it (web/assets/auth.js).
void pbkdf2(const char* password, const uint8_t* salt, size_t salt_length, uint32_t iterations,
            uint8_t out[ht_crypto::kSha256Size]) {
  const uint8_t* key = reinterpret_cast<const uint8_t*>(password);
  const size_t key_length = strlen(password);
  std::vector<uint8_t> first(salt, salt + salt_length);
  first.insert(first.end(), {0, 0, 0, 1});
  uint8_t u[ht_crypto::kSha256Size];
  ht_crypto::hmacSha256(key, key_length, first.data(), first.size(), u);
  memcpy(out, u, sizeof(u));
  for (uint32_t n = 1; n < iterations; ++n) {
    ht_crypto::hmacSha256(key, key_length, u, sizeof(u), u);
    for (size_t i = 0; i < sizeof(u); ++i) out[i] ^= u[i];
  }
}

// ---- The Bridge's end of one link connection ----

struct Peer {
  std::vector<uint8_t> rx;
  bool session = false;
  uint8_t from_panel[bl::kKeySize] = {};
  uint8_t to_panel[bl::kKeySize] = {};
  uint64_t rx_counter = 0;
  uint64_t tx_counter = 0;
  std::string id;
  std::string base;
  // The command channel inside the link.
  cc::Keys keys{};
  bool channel = false;
  uint8_t channel_session[cc::kSessionSize] = {};
  uint32_t data_seq = 0;
  cc::ReplayWindow window;
};

std::map<int, Peer> g_peers;
std::vector<uint8_t> g_frame(bl::kHeaderSize + bl::kMaxFrameLength);

// Message kinds for the page (web/bridge.js).
enum Kind { kConnected = 1, kPublish = 2, kSubscribe = 3, kUnsubscribe = 4, kClosed = 5, kCommand = 6 };

void tell_page(int kind, int id, const std::string& topic, const uint8_t* data, size_t length, bool retain) {
  // Runs on the browser's main thread (the page called ht_web_bridge_feed).
  EM_ASM({ if (Module.htBridgeMessage) Module.htBridgeMessage($0, $1, UTF8ToString($2, $3), HEAPU8.slice($4, $4 + $5), $6); },
         kind, id, topic.c_str(), static_cast<int>(topic.size()), data, static_cast<int>(length), retain ? 1 : 0);
}

bool send_frame(int id, Peer& peer, uint8_t type, const uint8_t* payload, size_t length, bool sealed) {
  if (length > bl::kMaxFrameLength - 1 - bl::kTagSize) return false;
  uint8_t* frame = g_frame.data();
  if (length) memmove(frame + bl::kHeaderSize + 1, payload, length);
  const size_t size = bl::finishFrame(sealed ? peer.to_panel : nullptr, peer.tx_counter, type, length,
                                        frame, g_frame.size());
  if (!size) return false;
  if (sealed) ++peer.tx_counter;
  return ht_web_net_give(id, frame, static_cast<int>(size)) == static_cast<int>(size);
}

bool send_publish(int id, Peer& peer, const std::string& topic, const uint8_t* data, size_t length, bool retain) {
  if (length > bl::kMaxPayloadLength) return false;
  std::vector<uint8_t> payload(3 + topic.size() + length);
  const size_t head = bl::publishHeader(topic.data(), topic.size(), retain, payload.data(), payload.size());
  if (!head) return false;
  if (length) memcpy(payload.data() + head, data, length);
  return send_frame(id, peer, bl::kPublish, payload.data(), payload.size(), true);
}

// A command channel message to the panel on {base}/secure/bridge.
bool send_channel(int id, Peer& peer, const cc::Header& header, const uint8_t* body, size_t length) {
  std::vector<uint8_t> plaintext(cc::kMaxPlaintextLength);
  const size_t plain = cc::buildPlaintext(header, body, length, plaintext.data(), plaintext.size());
  if (!plain) return false;
  const std::string topic = peer.base + "/secure/bridge";
  uint8_t nonce[ht_crypto::kAeadNonceSize];
  secure_random::fill(nonce, sizeof(nonce));
  std::vector<uint8_t> scratch(plain + ht_crypto::kAeadTagSize);
  std::vector<char> envelope(cc::kMaxEnvelopeLength + 1);
  const size_t sealed = cc::sealEnvelope(peer.keys.bridge_to_panel, peer.keys.key_id, nonce, topic.c_str(),
                                         plaintext.data(), plain, scratch.data(), envelope.data(), envelope.size());
  ht_crypto::secureZero(plaintext.data(), plaintext.size());
  if (!sealed) return false;
  return send_publish(id, peer, topic, reinterpret_cast<const uint8_t*>(envelope.data()), sealed, false);
}

// A sealed message of the panel on {base}/secure/panel.
void open_channel(int id, Peer& peer, const std::string& topic, const uint8_t* data, size_t length) {
  std::vector<uint8_t> work(2 * cc::kMaxPlaintextLength + ht_crypto::kAeadTagSize);
  uint8_t* plaintext = work.data();
  uint8_t* scratch = work.data() + cc::kMaxPlaintextLength;
  size_t plain = 0;
  if (cc::openEnvelope(peer.keys.panel_to_bridge, peer.keys.key_id, topic.c_str(),
                       reinterpret_cast<const char*>(data), length, scratch, plaintext, &plain) != cc::OpenResult::Ok) {
    printf("[DemoBridge] A sealed panel message did not open\n");
    return;
  }
  cc::Header header;
  const uint8_t* body = nullptr;
  size_t body_length = 0;
  if (!cc::parsePlaintext(plaintext, plain, header, &body, &body_length)) return;
  if (header.type == cc::MessageType::Hello) {
    // A new session for the challenge in the name, as the Bridge answers.
    secure_random::fill(peer.channel_session, sizeof(peer.channel_session));
    peer.channel = true;
    peer.data_seq = 0;
    peer.window = cc::ReplayWindow();
    cc::Header answer;
    answer.type = cc::MessageType::Session;
    answer.has_session = true;
    memcpy(answer.session, peer.channel_session, cc::kSessionSize);
    answer.seq = 0;
    strcpy(answer.name, header.name);
    send_channel(id, peer, answer, nullptr, 0);
    return;
  }
  if (header.type != cc::MessageType::Command) return;
  if (!peer.channel || !header.has_session ||
      !ht_crypto::equalConstantTime(header.session, peer.channel_session, cc::kSessionSize) ||
      !cc::acceptSequence(peer.window, header.seq)) {
    // Unknown session: ask for a new one, like the Bridge after a restart.
    cc::Header rekey;
    rekey.type = cc::MessageType::Rekey;
    send_channel(id, peer, rekey, nullptr, 0);
    return;
  }
  tell_page(kCommand, id, peer.base + "/cmnd/" + header.name, body, body_length, false);
}

void hello(int id, Peer& peer, const uint8_t* payload, size_t length) {
  const char* json = reinterpret_cast<const char*>(payload);
  auto field = [&](const char* key) {
    const char* value = nullptr;
    size_t value_length = 0;
    return bl::findStringField(json, length, key, &value, &value_length) ? std::string(value, value_length)
                                                                           : std::string();
  };
  const std::string mode = field("mode"), nonce_hex = field("n");
  peer.id = field("id");
  peer.base = field("base");
  uint8_t key[cc::kPairKeySize];
  uint8_t panel_nonce[bl::kNonceSize];
  if (mode != "session" || peer.id.empty() || peer.base.empty() || !load_pairing_key(key) ||
      !ht_crypto::hexDecode(nonce_hex.data(), nonce_hex.size(), panel_nonce, sizeof(panel_nonce))) {
    static const char kRefuse[] = "{\"v\":1,\"r\":\"unknown\"}";
    send_frame(id, peer, bl::kRefuse, reinterpret_cast<const uint8_t*>(kRefuse), sizeof(kRefuse) - 1, false);
    printf("[DemoBridge] Hello refused (%s)\n", mode.c_str());
    return;
  }
  cc::deriveKeys(key, peer.keys);
  if (field("kid") != peer.keys.key_id) printf("[DemoBridge] The panel names another pairing key\n");
  uint8_t bridge_nonce[bl::kNonceSize];
  secure_random::fill(bridge_nonce, sizeof(bridge_nonce));
  char nonce_text[2 * bl::kNonceSize + 1];
  ht_crypto::hexEncode(bridge_nonce, sizeof(bridge_nonce), nonce_text, sizeof(nonce_text));
  const std::string welcome = std::string("{\"v\":1,\"n\":\"") + nonce_text + "\"}";
  bl::sessionKeys(key, peer.id.c_str(), peer.base.c_str(), panel_nonce, bridge_nonce, peer.from_panel,
                    peer.to_panel);
  ht_crypto::secureZero(key, sizeof(key));
  send_frame(id, peer, bl::kWelcome, reinterpret_cast<const uint8_t*>(welcome.data()), welcome.size(), false);
  peer.session = true;
  peer.rx_counter = 0;
  peer.tx_counter = 0;
  send_frame(id, peer, bl::kReady, nullptr, 0, true);
}

// One whole frame of the panel; false ends the connection.
bool frame(int id, Peer& peer, uint8_t* header, uint8_t* body, size_t body_length) {
  if (!peer.session) {
    if (body[0] != bl::kHello || body_length > 1 + bl::kMaxHelloLength) return false;
    hello(id, peer, body + 1, body_length - 1);
    return peer.session;
  }
  size_t length = 0;
  if (!bl::openFrame(peer.from_panel, peer.rx_counter, header, body, body_length, &length)) {
    printf("[DemoBridge] A panel frame did not open\n");
    return false;
  }
  ++peer.rx_counter;
  const uint8_t type = body[0];
  const uint8_t* payload = body + 1;
  switch (type) {
    case bl::kReady:
      tell_page(kConnected, id, peer.base, reinterpret_cast<const uint8_t*>(peer.id.data()), peer.id.size(), false);
      return true;
    case bl::kPublish: {
      bl::Publish publish;
      if (!bl::parsePublish(payload, length, publish)) return false;
      const std::string topic(publish.topic, publish.topic_length);
      if (topic == peer.base + "/secure/panel") {
        open_channel(id, peer, topic, publish.data, publish.data_length);
      } else {
        tell_page(kPublish, id, topic, publish.data, publish.data_length, publish.retain);
      }
      return true;
    }
    case bl::kSubscribe:
    case bl::kUnsubscribe: {
      const std::string topic(reinterpret_cast<const char*>(payload), length);
      tell_page(type == bl::kSubscribe ? kSubscribe : kUnsubscribe, id, topic, nullptr, 0, false);
      return true;
    }
    case bl::kPing:
      return send_frame(id, peer, bl::kPong, nullptr, 0, true);
    default:
      // Streams from the panel (none in the demo) and pongs.
      return true;
  }
}

}  // namespace

extern "C" {

// Before setup(): a paired panel with the Bridge's address and a Web Admin
// password, made with the panel's own records. An existing pairing stays.
void ht_web_prepare() {
  uint8_t key[cc::kPairKeySize];
  if (!load_pairing_key(key)) {
    secure_random::fill(key, sizeof(key));
    printf("[DemoBridge] New pairing: %s\n", store_pairing_key(key) ? "stored" : "not stored");
  }
  ht_crypto::secureZero(key, sizeof(key));
  link_config::load();
  if (!link_config::configured()) {
    link_config::Settings settings{};
    strncpy(settings.host, kBridgeHost, sizeof(settings.host) - 1);
    settings.port = kBridgePort;
    printf("[DemoBridge] Bridge address: %s\n", link_config::save(settings) ? "stored" : "not stored");
  }
  // On Wi-Fi like most panels (platform/include/WiFi.h): a panel without a
  // network of its own joins the demo's. A choice made later in the demo, such
  // as Ethernet, stays.
  Preferences config;
  if (config.begin(kConfigNamespace, false)) {
    if (config.getString("wifi_ssid").isEmpty()) {
      config.putString("wifi_ssid", kWifiName);
      config.putString("wifi_pass", kWifiPassword);
      config.putBool("eth_mode", false);
      printf("[DemoBridge] Wi-Fi network: %s\n", kWifiName);
    }
    config.end();
  }
  if (!web_admin_auth::enabled()) {
    uint8_t salt[web_admin_auth::kSaltSize];
    uint8_t derived[web_admin_auth::kKeySize];
    secure_random::fill(salt, sizeof(salt));
    pbkdf2(kDemoPassword, salt, sizeof(salt), kDemoIterations, derived);
    web_admin_auth::setCredential(salt, kDemoIterations, derived);
    ht_crypto::secureZero(derived, sizeof(derived));
  }
}

// Bytes the panel sent on a link connection (the page reads them from the
// connection and hands them here).
EMSCRIPTEN_KEEPALIVE void ht_web_bridge_feed(int id, const uint8_t* data, int length) {
  Peer& peer = g_peers[id];
  peer.rx.insert(peer.rx.end(), data, data + length);
  size_t at = 0;
  bool ok = true;
  while (ok && peer.rx.size() - at >= bl::kHeaderSize) {
    uint8_t* header = peer.rx.data() + at;
    const size_t body_length = bl::frameLength(header);
    if (!body_length) { ok = false; break; }
    if (peer.rx.size() - at < bl::kHeaderSize + body_length) break;
    ok = frame(id, peer, header, header + bl::kHeaderSize, body_length);
    at += bl::kHeaderSize + body_length;
  }
  peer.rx.erase(peer.rx.begin(), peer.rx.begin() + static_cast<ptrdiff_t>(at));
  if (!ok) {
    g_peers.erase(id);
    ht_web_net_close(id);
    tell_page(kClosed, id, std::string(), nullptr, 0, false);
  }
}

EMSCRIPTEN_KEEPALIVE void ht_web_bridge_closed(int id) { g_peers.erase(id); }

// A message of the Bridge to the panel.
EMSCRIPTEN_KEEPALIVE int ht_web_bridge_publish(int id, const char* topic, const uint8_t* data, int length,
                                               int retain) {
  auto it = g_peers.find(id);
  if (it == g_peers.end() || !it->second.session) return 0;
  return send_publish(id, it->second, topic, data, static_cast<size_t>(length), retain != 0) ? 1 : 0;
}

// Sealed data of the Bridge to the panel (entity search answers, messages).
EMSCRIPTEN_KEEPALIVE int ht_web_bridge_data(int id, const char* name, const uint8_t* data, int length) {
  auto it = g_peers.find(id);
  if (it == g_peers.end() || !it->second.channel || !cc::validName(name)) return 0;
  Peer& peer = it->second;
  cc::Header header;
  header.type = cc::MessageType::Data;
  header.has_session = true;
  memcpy(header.session, peer.channel_session, cc::kSessionSize);
  header.seq = ++peer.data_seq;
  strcpy(header.name, name);
  return send_channel(id, peer, header, data, static_cast<size_t>(length)) ? 1 : 0;
}

}  // extern "C"
