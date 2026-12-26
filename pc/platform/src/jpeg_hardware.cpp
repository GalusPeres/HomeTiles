// JPEG through the video block of the Raspberry Pi: camera frames, screensaver
// pictures and everything else of some size. The kernel offers the block of
// the Pi Zero to 4 as a V4L2 decoder (bcm2835-codec); the Pi 5 has none, and
// its processor does this easily. Nothing is taken on trust: the first
// pictures are decoded both ways and compared, and the block is only used
// when its picture is the same and it takes work off the processor.
//
// Off unless HOMETILES_JPEG_HARDWARE=1: on a Raspberry Pi Zero W the block gave
// no answer to its first picture (1280x800), and closing it then hung in the
// kernel (bcm2835_codec_stop_streaming, ret -62). The interface stood still
// for 12 seconds after every start (report of 2026-12-17). Before it is on
// again, the trial has to run outside the interface's thread.
#include "ht_jpeg_hardware.h"

#include <errno.h>
#include <fcntl.h>
#include <linux/videodev2.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <mutex>
#include <string>
#include <vector>

#include "ht_linux.h"

namespace {

// Below this the processor is done before the block is set up.
constexpr int kMinPixels = 200000;
constexpr int kMaxSide = 1920;
constexpr size_t kMaxJpeg = 1024 * 1024;
constexpr int kTrials = 5;
constexpr int kTimeoutMs = 400;
constexpr uint32_t kSlowestUs = 50000;  // still 20 frames a second
// Mean difference per color of 255; both round the colors their own way.
constexpr double kSamePicture = 5.0;

enum class State { Trial, Proven, Refused };
std::atomic<State> g_state{State::Trial};
std::mutex g_mutex;  // one picture at a time; a second one takes the software

int ask(int fd, unsigned long request, void* arg) {
  int r;
  do r = ioctl(fd, request, arg); while (r < 0 && errno == EINTR);
  return r;
}

uint32_t now_us() {
  timespec t;
  clock_gettime(CLOCK_MONOTONIC, &t);
  return static_cast<uint32_t>(t.tv_sec * 1000000LL + t.tv_nsec / 1000);
}

// What this thread has used of the processor; waiting does not count.
uint32_t worked_us() {
  timespec t;
  clock_gettime(CLOCK_THREAD_CPUTIME_ID, &t);
  return static_cast<uint32_t>(t.tv_sec * 1000000LL + t.tv_nsec / 1000);
}

class VideoBlock {
 public:
  ~VideoBlock() { close_all(); }

  bool decode(const HtJpegJob& job, uint16_t* out) {
    if (job.length > kMaxJpeg) return false;
    if (fd_ < 0 || width_ != job.width || height_ != job.height) {
      close_all();
      if (!open_for(job.width, job.height)) { close_all(); return false; }
    }
    if (!run(job, out)) { close_all(); return false; }
    return true;
  }

  const std::string& problem() const { return problem_; }

 private:
  struct Mapped { void* at = MAP_FAILED; size_t size = 0; };
  static constexpr uint32_t kIn = V4L2_BUF_TYPE_VIDEO_OUTPUT_MPLANE, kOut = V4L2_BUF_TYPE_VIDEO_CAPTURE_MPLANE;

  bool fail(const char* what) {
    problem_ = std::string(what) + ": " + strerror(errno);
    return false;
  }

  static bool offers(int fd, uint32_t type, uint32_t format) {
    v4l2_fmtdesc d{};
    d.type = type;
    for (; ask(fd, VIDIOC_ENUM_FMT, &d) == 0; ++d.index) if (d.pixelformat == format) return true;
    return false;
  }

  bool open_for(int width, int height) {
    for (int i = 0; fd_ < 0 && i < 64; ++i) {
      const int fd = open(("/dev/video" + std::to_string(i)).c_str(), O_RDWR | O_NONBLOCK | O_CLOEXEC);
      if (fd < 0) continue;
      v4l2_capability cap{};
      const bool fits = ask(fd, VIDIOC_QUERYCAP, &cap) == 0 && (cap.device_caps & V4L2_CAP_VIDEO_M2M_MPLANE) &&
                        offers(fd, kIn, V4L2_PIX_FMT_MJPEG) && offers(fd, kOut, V4L2_PIX_FMT_RGB565);
      if (fits) fd_ = fd; else close(fd);
    }
    if (fd_ < 0) { problem_ = "no decoder for JPEG"; return false; }
    width_ = width;
    height_ = height;
    v4l2_event_subscription changes{};
    changes.type = V4L2_EVENT_SOURCE_CHANGE;
    if (ask(fd_, VIDIOC_SUBSCRIBE_EVENT, &changes) != 0) return fail("events");
    v4l2_format f{};
    f.type = kIn;
    f.fmt.pix_mp.width = static_cast<uint32_t>(width);
    f.fmt.pix_mp.height = static_cast<uint32_t>(height);
    f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_MJPEG;
    f.fmt.pix_mp.field = V4L2_FIELD_NONE;
    f.fmt.pix_mp.colorspace = V4L2_COLORSPACE_JPEG;
    f.fmt.pix_mp.num_planes = 1;
    f.fmt.pix_mp.plane_fmt[0].sizeimage = kMaxJpeg;
    if (ask(fd_, VIDIOC_S_FMT, &f) != 0) return fail("input format");
    v4l2_requestbuffers want{};
    want.count = 1;
    want.type = kIn;
    want.memory = V4L2_MEMORY_MMAP;
    if (ask(fd_, VIDIOC_REQBUFS, &want) != 0 || !map(kIn, 0, &in_)) return fail("input buffer");
    uint32_t type = kIn;
    if (!start_output(true) || ask(fd_, VIDIOC_STREAMON, &type) != 0) return problem_.empty() ? fail("start") : false;
    return true;
  }

  bool map(uint32_t type, uint32_t index, Mapped* m) {
    v4l2_plane plane{};
    v4l2_buffer b{};
    b.type = type;
    b.memory = V4L2_MEMORY_MMAP;
    b.index = index;
    b.m.planes = &plane;
    b.length = 1;
    if (ask(fd_, VIDIOC_QUERYBUF, &b) != 0) return false;
    m->size = plane.length;
    m->at = mmap(nullptr, m->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, plane.m.mem_offset);
    return m->at != MAP_FAILED;
  }

  // The side the pictures come out of; again whenever the block announces
  // another layout for them, which is then the one it has set itself.
  bool start_output(bool first) {
    uint32_t type = kOut;
    if (!first) {
      ask(fd_, VIDIOC_STREAMOFF, &type);
      unmap_output();
      v4l2_requestbuffers none{};
      none.type = kOut;
      none.memory = V4L2_MEMORY_MMAP;
      if (ask(fd_, VIDIOC_REQBUFS, &none) != 0) return fail("old pictures");
    }
    v4l2_format f{};
    f.type = kOut;
    if (ask(fd_, VIDIOC_G_FMT, &f) != 0) return fail("picture format");
    if (first) {
      f.fmt.pix_mp.pixelformat = V4L2_PIX_FMT_RGB565;
      f.fmt.pix_mp.width = static_cast<uint32_t>(width_);
      f.fmt.pix_mp.height = static_cast<uint32_t>(height_);
      f.fmt.pix_mp.num_planes = 1;
      f.fmt.pix_mp.plane_fmt[0] = {};
      if (ask(fd_, VIDIOC_S_FMT, &f) != 0) return fail("picture format");
    }
    line_ = f.fmt.pix_mp.plane_fmt[0].bytesperline;
    lines_ = f.fmt.pix_mp.height;
    if (f.fmt.pix_mp.pixelformat != V4L2_PIX_FMT_RGB565 || line_ < static_cast<uint32_t>(width_) * 2 || lines_ < static_cast<uint32_t>(height_)) {
      problem_ = "another picture layout than asked for";
      return false;
    }
    v4l2_requestbuffers want{};
    want.count = 2;
    want.type = kOut;
    want.memory = V4L2_MEMORY_MMAP;
    if (ask(fd_, VIDIOC_REQBUFS, &want) != 0 || want.count == 0) return fail("picture buffers");
    out_.resize(want.count);
    for (uint32_t i = 0; i < want.count; ++i) if (!map(kOut, i, &out_[i]) || !give_back(i)) return fail("picture buffers");
    if (ask(fd_, VIDIOC_STREAMON, &type) != 0) return fail("start");
    return true;
  }

  bool give_back(uint32_t index) {
    v4l2_plane plane{};
    v4l2_buffer b{};
    b.type = kOut;
    b.memory = V4L2_MEMORY_MMAP;
    b.index = index;
    b.m.planes = &plane;
    b.length = 1;
    plane.length = static_cast<uint32_t>(out_[index].size);
    return ask(fd_, VIDIOC_QBUF, &b) == 0;
  }

  bool run(const HtJpegJob& job, uint16_t* out) {
    const uint32_t started = now_us();
    if (job.length > in_.size) { problem_ = "picture file too large"; return false; }
    memcpy(in_.at, job.data, job.length);
    v4l2_plane plane{};
    v4l2_buffer b{};
    b.type = kIn;
    b.memory = V4L2_MEMORY_MMAP;
    b.field = V4L2_FIELD_NONE;
    b.m.planes = &plane;
    b.length = 1;
    plane.bytesused = static_cast<uint32_t>(job.length);
    plane.length = static_cast<uint32_t>(in_.size);
    if (ask(fd_, VIDIOC_QBUF, &b) != 0) return fail("hand over");
    bool have_picture = false, have_input = false;
    while (!have_picture || !have_input) {
      const int left = kTimeoutMs - static_cast<int>((now_us() - started) / 1000);
      pollfd p{fd_, static_cast<short>(POLLPRI | (have_picture ? 0 : POLLIN) | (have_input ? 0 : POLLOUT)), 0};
      if (left <= 0 || poll(&p, 1, left) <= 0) { problem_ = "no answer"; return false; }
      if (p.revents & POLLPRI) {
        v4l2_event e{};
        if (ask(fd_, VIDIOC_DQEVENT, &e) == 0 && e.type == V4L2_EVENT_SOURCE_CHANGE && !start_output(false)) return false;
        continue;
      }
      if (p.revents & POLLOUT) have_input = take(kIn, &b, &plane) || have_input;
      if (!have_picture && (p.revents & POLLIN) && take(kOut, &b, &plane)) {
        if ((b.flags & V4L2_BUF_FLAG_ERROR) || plane.bytesused < line_ * static_cast<uint32_t>(height_)) { problem_ = "damaged picture"; return false; }
        copy(job, static_cast<const uint8_t*>(out_[b.index].at), out);
        have_picture = true;
        if (!give_back(b.index)) return fail("give back");
      }
      if ((p.revents & POLLERR) && !(p.revents & (POLLIN | POLLOUT))) { problem_ = "decoder stopped"; return false; }
    }
    return true;
  }

  bool take(uint32_t type, v4l2_buffer* b, v4l2_plane* plane) {
    *b = {};
    *plane = {};
    b->type = type;
    b->memory = V4L2_MEMORY_MMAP;
    b->m.planes = plane;
    b->length = 1;
    return ask(fd_, VIDIOC_DQBUF, b) == 0;
  }

  // Into the caller's rows, the last pixel and row repeated into the padding.
  void copy(const HtJpegJob& job, const uint8_t* from, uint16_t* out) const {
    for (int y = 0; y < job.height; ++y) {
      uint16_t* to = out + static_cast<size_t>(y) * job.stride;
      memcpy(to, from + static_cast<size_t>(y) * line_, static_cast<size_t>(job.width) * 2);
      if (job.swapped) for (int x = 0; x < job.width; ++x) to[x] = __builtin_bswap16(to[x]);
      std::fill(to + job.width, to + job.stride, to[job.width - 1]);
    }
    for (int y = job.height; y < job.rows; ++y) memcpy(out + static_cast<size_t>(y) * job.stride, out + static_cast<size_t>(job.height - 1) * job.stride, static_cast<size_t>(job.stride) * 2);
  }

  void unmap_output() {
    for (const Mapped& m : out_) if (m.at != MAP_FAILED) munmap(m.at, m.size);
    out_.clear();
  }

  void close_all() {
    unmap_output();
    if (in_.at != MAP_FAILED) munmap(in_.at, in_.size);
    in_ = Mapped{};
    if (fd_ >= 0) close(fd_);
    fd_ = -1;
  }

  int fd_ = -1, width_ = 0, height_ = 0;
  uint32_t line_ = 0, lines_ = 0;
  Mapped in_;
  std::vector<Mapped> out_;
  std::string problem_;
};

VideoBlock& block() { static VideoBlock b; return b; }

double difference(const HtJpegJob& job, const std::vector<uint16_t>& other) {
  uint64_t sum = 0;
  for (int y = 0; y < job.height; ++y) {
    for (int x = 0; x < job.width; ++x) {
      const size_t at = static_cast<size_t>(y) * job.stride + x;
      uint32_t a = job.out[at], b = other[at];
      if (job.swapped) { a = __builtin_bswap16(static_cast<uint16_t>(a)); b = __builtin_bswap16(static_cast<uint16_t>(b)); }
      sum += static_cast<uint32_t>(abs(static_cast<int>(a >> 11) - static_cast<int>(b >> 11)) * 8 +
                                   abs(static_cast<int>((a >> 5) & 63) - static_cast<int>((b >> 5) & 63)) * 4 +
                                   abs(static_cast<int>(a & 31) - static_cast<int>(b & 31)) * 8);
    }
  }
  return static_cast<double>(sum) / (3.0 * job.width * job.height);
}

struct Trial { int done = 0; uint64_t software = 0, hardware = 0, took = 0; double apart = 0; } g_trial;

void refuse(const std::string& why) {
  g_state = State::Refused;
  printf("[Linux] Pictures: by the processor (%s)\n", why.c_str());
  fflush(stdout);
}

}  // namespace

bool ht_jpeg_hardware_wanted(int width, int height) {
  static const bool on = [] { const char* v = getenv("HOMETILES_JPEG_HARDWARE"); return v && *v == '1'; }();
  return on && g_state != State::Refused && width <= kMaxSide && height <= kMaxSide && width * height >= kMinPixels;
}

bool ht_jpeg_hardware_proven() { return g_state == State::Proven; }

bool ht_jpeg_hardware_decode(const HtJpegJob& job, uint32_t software_us) {
  std::unique_lock<std::mutex> lock(g_mutex, std::try_to_lock);
  if (!lock || g_state == State::Refused) return false;
  if (g_state == State::Proven) {
    static int failed = 0;
    if (block().decode(job, job.out)) { failed = 0; return true; }
    if (++failed >= 3) refuse(block().problem());
    return false;
  }
  std::vector<uint16_t> picture(static_cast<size_t>(job.stride) * job.rows);
  const uint32_t started = now_us(), work = worked_us();
  if (!block().decode(job, picture.data())) { refuse(block().problem()); return false; }
  const uint32_t took = now_us() - started;
  // The first one includes setting the block up.
  if (g_trial.done++ == 0) { printf("[Linux] Video block: first picture %dx%d after %.1f ms\n", job.width, job.height, took / 1000.0); return false; }
  g_trial.software += software_us;
  g_trial.hardware += worked_us() - work;
  g_trial.took += took;
  g_trial.apart = std::max(g_trial.apart, difference(job, picture));
  if (g_trial.done < kTrials) return false;
  const int n = kTrials - 1;
  const bool same = g_trial.apart <= kSamePicture;
  const bool better = g_trial.hardware < g_trial.software * 7 / 10 && g_trial.took / n < kSlowestUs;
  printf("[Linux] Pictures %dx%d: %.1f ms of the processor without, %.1f ms with the video block (ready after %.1f ms), difference %.2f of 255\n",
         job.width, job.height, g_trial.software / 1000.0 / n, g_trial.hardware / 1000.0 / n, g_trial.took / 1000.0 / n, g_trial.apart);
  if (same && better) {
    g_state = State::Proven;
    printf("[Linux] Pictures: by the video block\n");
    fflush(stdout);
  } else {
    refuse(same ? "the video block saves nothing" : "the video block's picture differs");
  }
  return false;
}
