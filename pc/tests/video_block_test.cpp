// The JPEG path through the video block against a stand-in for the kernel's
// bcm2835-codec driver: the same order of calls, the same answers (as read in
// its source), including the new layout it announces with the first picture.
//   tests/video_block_test.sh
#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <deque>
#include <mutex>
#include <string>
#include <thread>
#include <vector>
#include <atomic>
#include <algorithm>
#include <fcntl.h>
#include <poll.h>
#include <unistd.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/videodev2.h>
#include <jpeglib.h>

#include "driver/jpeg_decode.h"

enum class Mood { Good, Tinted, Silent, Damaged, Missing, Dies } mood = Mood::Good;
static int rule_breaks = 0, opened = 0, pictures = 0, layouts = 0;
static void broke(const char* what) { ++rule_breaks; printf("FAIL rule: %s\n", what); }

struct Stand {
  bool open = false, in_on = false, out_on = false, announced = false, event = false, subscribed = false;
  uint32_t w = 0, h = 0, coded_h = 0, line = 0;
  std::vector<uint8_t> in; std::vector<std::vector<uint8_t>> out;
  std::deque<uint32_t> empty; std::deque<uint32_t> full; bool in_busy = false, in_done = false; std::vector<uint8_t> held;
} st;

static std::vector<uint16_t> software(const uint8_t* data, size_t size, uint32_t w, uint32_t h) {
  jpeg_decompress_struct i{}; jpeg_error_mgr e; i.err = jpeg_std_error(&e); jpeg_create_decompress(&i); jpeg_mem_src(&i, data, size);
  jpeg_read_header(&i, TRUE); i.out_color_space = JCS_RGB; jpeg_start_decompress(&i);
  std::vector<uint16_t> p(size_t{w} * h); std::vector<uint8_t> row(w * 3u); JSAMPROW at = row.data();
  while (i.output_scanline < h) { const uint32_t y = i.output_scanline; jpeg_read_scanlines(&i, &at, 1);
    for (uint32_t x = 0; x < w; ++x) p[size_t{y} * w + x] = uint16_t(row[x * 3] >> 3 << 11 | row[x * 3 + 1] >> 2 << 5 | row[x * 3 + 2] >> 3); }
  jpeg_finish_decompress(&i); jpeg_destroy_decompress(&i); return p;
}
static void work() {  // the block takes the input and fills a picture, if it may
  if (st.in_busy && st.in_on && !st.announced) {
    st.announced = true; st.event = true; st.coded_h = (st.h + 15) / 16 * 16; st.line = (st.w * 2 + 31) / 32 * 32; ++layouts; st.out_on = false; st.held = st.in; return;
  }
  if (st.in_busy && st.held.empty()) st.held = st.in;
  if (st.held.empty() || st.event || !st.out_on || st.empty.empty() || mood == Mood::Silent) return;
  if (mood == Mood::Dies && pictures >= 8) return;
  const uint32_t i = st.empty.front(); st.empty.pop_front();
  std::vector<uint16_t> p;  // on its own thread: the real block does not use the processor either
  std::thread([&] { p = software(st.held.data(), st.held.size(), st.w, st.h); }).join();
  for (uint32_t y = 0; y < st.h; ++y) for (uint32_t x = 0; x < st.w; ++x) {
    uint16_t v = p[size_t{y} * st.w + x]; if (mood == Mood::Tinted) v = uint16_t((v & 0x07ff) | ((31 - (v >> 11)) << 11));
    memcpy(&st.out[i][size_t{y} * st.line + x * 2], &v, 2); }
  st.full.push_back(i); st.in_done = true; st.held.clear(); ++pictures;
}
static int no(int e) { errno = e; return -1; }
static int fake_open(const char* path, int) { if (strcmp(path, "/dev/video10") || mood == Mood::Missing) return no(ENOENT); if (st.open) broke("opened twice"); st = Stand{}; st.open = true; ++opened; return 1000; }
static int fake_close(int) { st.open = false; return 0; }
static void* fake_mmap(void*, size_t n, int, int, int, off_t at) { auto& b = at ? st.out[size_t(at) / 4096 - 1] : st.in; if (n != b.size()) broke("mapped another size"); return b.data(); }
static int fake_munmap(void*, size_t) { return 0; }
static int fake_poll(pollfd* p, nfds_t, int ms) {
  for (int round = 0; round < 2; ++round) { work(); p->revents = short((st.event ? POLLPRI : 0) | (!st.full.empty() ? POLLIN : 0) | (st.in_done ? POLLOUT : 0)); p->revents &= short(p->events | POLLERR); if (p->revents) return 1; }
  usleep(useconds_t(std::min(ms, 20)) * 1000); return ms > 20 ? 1 : 0;
}
static int fake_ioctl(int, unsigned long r, void* a) {
  const bool out_side = (r == VIDIOC_STREAMON || r == VIDIOC_STREAMOFF) && *static_cast<uint32_t*>(a) == V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;
  switch (r) {
    case VIDIOC_QUERYCAP: static_cast<v4l2_capability*>(a)->device_caps = V4L2_CAP_VIDEO_M2M_MPLANE; return 0;
    case VIDIOC_ENUM_FMT: { auto* d = static_cast<v4l2_fmtdesc*>(a); const uint32_t in[] = {V4L2_PIX_FMT_H264, V4L2_PIX_FMT_MJPEG}, o[] = {V4L2_PIX_FMT_YUV420, V4L2_PIX_FMT_RGB565}; if (d->index > 1) return no(EINVAL); d->pixelformat = (d->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE ? in : o)[d->index]; return 0; }
    case VIDIOC_SUBSCRIBE_EVENT: st.subscribed = true; return 0;
    case VIDIOC_S_FMT: { auto* f = static_cast<v4l2_format*>(a); auto& m = f->fmt.pix_mp;
      if (f->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) { st.w = m.width; st.h = m.height; st.coded_h = (m.height + 15) / 16 * 16; st.line = (m.width * 2 + 31) / 32 * 32; st.in.assign(m.plane_fmt[0].sizeimage, 0); }
      else { if (!st.out.empty()) return no(EBUSY); m.height = st.coded_h; m.plane_fmt[0].bytesperline = st.line; m.plane_fmt[0].sizeimage = st.line * st.coded_h; } return 0; }
    case VIDIOC_G_FMT: { auto& m = static_cast<v4l2_format*>(a)->fmt.pix_mp; m.pixelformat = V4L2_PIX_FMT_RGB565; m.width = st.w; m.height = st.coded_h; m.plane_fmt[0].bytesperline = st.line; return 0; }
    case VIDIOC_REQBUFS: { auto* q = static_cast<v4l2_requestbuffers*>(a); if (q->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) return 0; if (st.out_on) return no(EBUSY); st.out.assign(q->count, std::vector<uint8_t>(size_t{st.line} * st.coded_h)); st.empty.clear(); st.full.clear(); return 0; }
    case VIDIOC_QUERYBUF: { auto* b = static_cast<v4l2_buffer*>(a); const bool in = b->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE; b->m.planes[0].length = uint32_t(in ? st.in.size() : st.out[b->index].size()); b->m.planes[0].m.mem_offset = in ? 0 : (b->index + 1) * 4096; return 0; }
    case VIDIOC_QBUF: { auto* b = static_cast<v4l2_buffer*>(a); if (b->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) { if (st.in_busy) return no(EINVAL); st.in_busy = true; st.in_done = false; st.in.resize(st.in.size()); } else { if (b->index >= st.out.size() || std::count(st.empty.begin(), st.empty.end(), b->index)) { broke("buffer given twice"); return no(EINVAL); } st.empty.push_back(b->index); } return 0; }
    case VIDIOC_DQBUF: { auto* b = static_cast<v4l2_buffer*>(a); if (b->type == V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE) { if (!st.in_done) return no(EAGAIN); st.in_done = st.in_busy = false; return 0; }
      if (st.event) return no(EPIPE); if (st.full.empty()) return no(EAGAIN); b->index = st.full.front(); st.full.pop_front(); b->m.planes[0].bytesused = st.line * st.coded_h; if (mood == Mood::Damaged) b->flags = V4L2_BUF_FLAG_ERROR; return 0; }
    case VIDIOC_DQEVENT: if (!st.event) return no(ENOENT); static_cast<v4l2_event*>(a)->type = V4L2_EVENT_SOURCE_CHANGE; st.event = false; return 0;
    case VIDIOC_STREAMON: (out_side ? st.out_on : st.in_on) = true; return 0;
    case VIDIOC_STREAMOFF: (out_side ? st.out_on : st.in_on) = false; if (out_side) { st.empty.clear(); st.full.clear(); } return 0;
  }
  broke("unknown call"); return no(ENOTTY);
}
#define open(p, f) fake_open(p, f)
#define close fake_close
#define ioctl fake_ioctl
#define poll(p, n, t) fake_poll(p, n, t)
#define pollfd pollfd
#define mmap fake_mmap
#define munmap fake_munmap
// On this PC the processor alone is faster; a Pi's takes about ten times as
// long for the decoding, so the rest counts for a tenth here.
static int slow_clock(clockid_t id, timespec* t) {
  const int r = clock_gettime(id, t);
  if (id == CLOCK_THREAD_CPUTIME_ID) { const long long n = (t->tv_sec * 1000000000LL + t->tv_nsec) / 10; t->tv_sec = n / 1000000000; t->tv_nsec = long(n % 1000000000); }
  return r;
}
#define clock_gettime slow_clock
#include "../platform/src/jpeg_hardware.cpp"
#undef open
#undef close
#undef ioctl
#undef poll
#undef mmap
#undef munmap
#undef clock_gettime
#include "../platform/src/jpeg.cpp"

static std::vector<uint8_t> file(int w, int h, int seed) {
  jpeg_compress_struct i{}; jpeg_error_mgr e; i.err = jpeg_std_error(&e); jpeg_create_compress(&i); unsigned char* b = nullptr; unsigned long n = 0; jpeg_mem_dest(&i, &b, &n);
  i.image_width = JDIMENSION(w); i.image_height = JDIMENSION(h); i.input_components = 3; i.in_color_space = JCS_RGB; jpeg_set_defaults(&i); jpeg_set_quality(&i, 85, TRUE); jpeg_start_compress(&i, TRUE);
  std::vector<uint8_t> row(size_t(w) * 3); JSAMPROW at = row.data();
  while (i.next_scanline < i.image_height) { const int y = int(i.next_scanline); for (int x = 0; x < w; ++x) { row[size_t(x) * 3] = uint8_t(x * 255 / w); row[size_t(x) * 3 + 1] = uint8_t(y * 255 / h); row[size_t(x) * 3 + 2] = uint8_t(((x + seed * 9) / 40 + y / 40) % 2 * 160 + 40); } jpeg_write_scanlines(&i, &at, 1); }
  jpeg_finish_compress(&i); std::vector<uint8_t> r(b, b + n); jpeg_destroy_compress(&i); free(b); return r;
}

int main(int argc, char** argv) {
  const std::string name = argc > 1 ? argv[1] : "good";
  mood = name == "tinted" ? Mood::Tinted : name == "silent" ? Mood::Silent : name == "damaged" ? Mood::Damaged : name == "missing" ? Mood::Missing : name == "dies" ? Mood::Dies : Mood::Good;
  setenv("HOMETILES_JPEG_HARDWARE", "1", 1);
  jpeg_decoder_handle_t engine; jpeg_decode_engine_cfg_t ec{}; jpeg_new_decoder_engine(&ec, &engine);
  int wrong = 0;
  for (int n = 0; n < 16; ++n) {
    const int w = n < 12 ? 752 : 1280, h = n < 12 ? 424 : 800, stride = (w + 15) / 16 * 16, rows = (h + 15) / 16 * 16;
    const auto jpg = file(w, h, n); jpeg_decode_cfg_t cfg{}; cfg.output_format = JPEG_DECODE_OUT_FORMAT_RGB565; cfg.rgb_order = n % 2 ? JPEG_DEC_RGB_ELEMENT_ORDER_RGB : JPEG_DEC_RGB_ELEMENT_ORDER_BGR;
    std::vector<uint16_t> out(size_t(stride) * rows, 0x1234); uint32_t written = 0;
    const esp_err_t r = jpeg_decoder_process(engine, &cfg, jpg.data(), uint32_t(jpg.size()), reinterpret_cast<uint8_t*>(out.data()), uint32_t(out.size() * 2), &written);
    const auto want = software(jpg.data(), jpg.size(), uint32_t(w), uint32_t(h)); uint64_t sum = 0;
    for (int y = 0; y < rows; ++y) for (int x = 0; x < stride; ++x) { uint16_t v = out[size_t(y) * stride + x]; if (n % 2) v = __builtin_bswap16(v); const uint16_t t = want[size_t(std::min(y, h - 1)) * w + std::min(x, w - 1)]; sum += uint64_t(std::abs((v >> 11) - (t >> 11)) * 8 + std::abs((v >> 5 & 63) - (t >> 5 & 63)) * 4 + std::abs((v & 31) - (t & 31)) * 8); }
    if (r != ESP_OK || written != out.size() * 2 || double(sum) / 3 / (double(stride) * rows) > 4) { ++wrong; printf("FAIL picture %d: result %d, off by %.1f\n", n, r, double(sum) / 3 / (double(stride) * rows)); }
  }
  jpeg_del_decoder_engine(engine);
  const bool used = ht_jpeg_hardware_proven(), expected = mood == Mood::Good;
  printf("%s: %d wrong pictures, %d broken rules, block used: %s, %d pictures from it, %d layouts, opened %d times -> %s\n", name.c_str(), wrong, rule_breaks, used ? "yes" : "no", pictures, layouts, opened,
         !wrong && !rule_breaks && used == expected ? "ok" : "FAILED");
  return wrong || rule_breaks || used != expected;
}
