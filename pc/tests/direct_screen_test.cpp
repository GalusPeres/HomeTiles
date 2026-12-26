// What the display hardware makes of the panel's picture, read back from the
// kernel's virtual screen (vkms) through its writeback connector. Runs in a
// virtual machine: tests/direct_screen_test.sh
#include <algorithm>
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <poll.h>
#define private public
#include "../platform/src/output_drm.cpp"
#undef private
void ht_linux_mark(const char*) {}

static int failures = 0;
static void check(bool ok, const char* format, ...) {
  va_list args; va_start(args, format);
  printf(ok ? "ok   " : "FAIL "); vprintf(format, args); printf("\n"); va_end(args);
  if (!ok) ++failures;
}

struct Shot { std::vector<uint32_t> pixels; int w = 0, h = 0; };

// One frame as the screen would get it.
static Shot capture(DrmOutput& out) {
  Shot shot{{}, out.mode_.hdisplay, out.mode_.vdisplay};
  drmSetClientCap(out.fd_, DRM_CLIENT_CAP_WRITEBACK_CONNECTORS, 1);
  drmModeRes* res = drmModeGetResources(out.fd_);
  uint32_t writeback = 0;
  for (int i = 0; i < res->count_connectors; ++i) {
    drmModeConnector* c = drmModeGetConnector(out.fd_, res->connectors[i]);
    if (c->connector_type == DRM_MODE_CONNECTOR_WRITEBACK) writeback = c->connector_id;
    drmModeFreeConnector(c);
  }
  Buffer screen = out.buffer_;
  out.buffer_ = Buffer{};
  if (!writeback || !out.make_buffer(shot.w, shot.h, DRM_FORMAT_XRGB8888)) { check(false, "no writeback connector"); return shot; }
  Buffer target = out.buffer_;
  out.buffer_ = screen;
  int fence = -1;
  drmModeAtomicReq* r = drmModeAtomicAlloc();
  drmModeAtomicAddProperty(r, writeback, out.property(writeback, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID"), out.crtc_);
  drmModeAtomicAddProperty(r, writeback, out.property(writeback, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_FB_ID"), target.fb);
  drmModeAtomicAddProperty(r, writeback, out.property(writeback, DRM_MODE_OBJECT_CONNECTOR, "WRITEBACK_OUT_FENCE_PTR"), reinterpret_cast<uint64_t>(&fence));
  if (drmModeAtomicCommit(out.fd_, r, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr) != 0) check(false, "capture: %s", strerror(errno));
  // The virtual screen composes in software, in an emulated computer slowly.
  pollfd p{fence, POLLIN, 0};
  if (fence < 0 || poll(&p, 1, 30000) != 1) check(false, "the captured frame never finished");
  shot.pixels.resize(static_cast<size_t>(shot.w) * shot.h);
  for (int y = 0; y < shot.h; ++y) memcpy(&shot.pixels[static_cast<size_t>(y) * shot.w], target.map + static_cast<size_t>(y) * target.pitch, shot.w * 4u);
  drmModeAtomicFree(r);
  drmModeFreeResources(res);
  return shot;
}

static uint32_t wide(uint16_t c) {
  uint32_t r = c >> 11, g = (c >> 5) & 63, b = c & 31;
  return ((r << 3) | (r >> 2)) << 16 | ((g << 2) | (g >> 4)) << 8 | ((b << 3) | (b >> 2));
}
static int apart(uint32_t a, uint32_t b) {
  int most = 0;
  for (int s = 0; s <= 16; s += 8) most = std::max(most, std::abs(static_cast<int>((a >> s) & 255) - static_cast<int>((b >> s) & 255)));
  return most;
}

int main(int argc, char** argv) {
  const int w = argc > 1 ? atoi(argv[1]) : 1024, h = argc > 2 ? atoi(argv[2]) : 600;
  std::vector<uint16_t> picture(static_cast<size_t>(w) * h);
  for (int y = 0; y < h; ++y) for (int x = 0; x < w; ++x) picture[static_cast<size_t>(y) * w + x] = static_cast<uint16_t>(x * 64 + y * 7);
  std::mutex guard;
  DrmOutput out;
  if (!out.begin(w, h, picture.data(), &guard)) { puts("FAIL no screen"); return 1; }
  check(out.direct(), "the hardware takes the picture itself");
  if (!out.direct()) return 1;
  { std::lock_guard<std::mutex> lock(guard); out.show(HtRect{0, 0, w, h}); }
  const auto compare = [&](const char* what, int level, int pointer_x, int pointer_y) {
    const Shot shot = capture(out);
    size_t wrong = 0, pointer = 0; int worst = 0;
    const size_t visible = pointer_x < 0 ? 0 : static_cast<size_t>(std::min(w - pointer_x, int{out.kPointerW})) * static_cast<size_t>(std::min(h - pointer_y, int{out.kPointerH}));
    for (int y = 0; y < shot.h; ++y) for (int x = 0; x < shot.w; ++x) {
      const int px = x - out.off_x_, py = y - out.off_y_;
      const bool inside = px >= 0 && py >= 0 && px < w && py < h;
      uint32_t want = inside ? wide(picture[static_cast<size_t>(py) * w + px]) : 0;
      if (level < 256) want = (((want >> 16) & 255) * level / 256) << 16 | (((want >> 8) & 255) * level / 256) << 8 | ((want & 255) * level / 256);
      const int d = apart(want, shot.pixels[static_cast<size_t>(y) * shot.w + x]);
      if (pointer_x >= 0 && px >= pointer_x && py >= pointer_y && px < pointer_x + out.kPointerW && py < pointer_y + out.kPointerH) { pointer += d > 2; continue; }
      worst = std::max(worst, d);
      wrong += d > 2;
    }
    check(wrong == 0, "%s: %zu wrong pixels of %d, largest difference %d of 255", what, wrong, shot.w * shot.h, worst);
    if (pointer_x >= 0) check(pointer > visible / 3, "%s: the pointer is there (%zu pixels)", what, pointer);
  };
  compare("picture in its place", 256, -1, -1);
  out.show_pointer(true, 300, 200);
  compare("with the pointer", 256, 300, 200);
  out.show_pointer(true, w - 5, h - 5);
  compare("pointer over the corner", 256, w - 5, h - 5);
  out.show_pointer(false, 0, 0);
  compare("pointer gone", 256, -1, -1);
  out.dim(128); compare("half brightness", 128, -1, -1);
  out.dim(0); compare("dark", 0, -1, -1);
  out.dim(256); compare("bright again", 256, -1, -1);
  for (int y = 100; y < 200; ++y) for (int x = 50; x < 90; ++x) picture[static_cast<size_t>(y) * w + x] = 0xF81F;
  { std::lock_guard<std::mutex> lock(guard); out.show(HtRect{50, 100, 90, 200}); }
  compare("a changed part", 256, -1, -1);
  printf("%s\n", failures ? "FAILED" : "PASSED");
  return failures != 0;
}
