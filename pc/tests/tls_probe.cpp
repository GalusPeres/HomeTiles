// Opens an HTTPS connection with the Arduino classes of the port and prints
// what arrives: tests/tls_probe.sh [host] [path]
#include <Arduino.h>
#include <NetworkClientSecure.h>
#include <psa/crypto.h>

void setup() {}
void loop() {}

int main(int argc, char** argv) {
  const char* host = argc > 1 ? argv[1] : "github.com";
  const char* path = argc > 2 ? argv[2] : "/GalusPeres/HomeTiles";
  psa_crypto_init();
  NetworkClientSecure client;
  client.setInsecure();
  client.setTimeout(8000);
  const int ok = client.connect(host, 443);
  printf("connect: %d\n", ok);
  if (!ok) return 1;
  String request = String("GET ") + path + " HTTP/1.1\r\nHost: " + host + "\r\nUser-Agent: HomeTiles\r\nConnection: close\r\n\r\n";
  printf("written: %d of %u\n", static_cast<int>(client.print(request)), request.length());
  String answer;
  const uint32_t start = millis();
  while (millis() - start < 8000 && answer.length() < 120) {
    if (client.available() > 0) answer += static_cast<char>(client.read());
    else if (!client.connected()) break;
    else delay(2);
  }
  printf("after %lu ms, connected %d: %s\n", millis() - start, client.connected(), answer.c_str());
  return answer.startsWith("HTTP/1.1 ") ? 0 : 1;
}
