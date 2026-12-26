// The panel on a real screen: the kernel's display interface (DRM/KMS) and
// every touch screen or mouse libinput knows. No window system in between.
// The display hardware of every Raspberry Pi reads the RGB565 picture as it
// is, places it on a larger screen and dims it ("direct"); a graphics card
// that cannot gets a converted picture in the screen's size ("plain").
//   HOMETILES_DRM_CARD   default: the first /dev/dri/card* with a connected screen
//   HOMETILES_DRM_PLAIN  1 = never direct
#include <errno.h>
#include <fcntl.h>
#include <libinput.h>
#include <libudev.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include <drm_fourcc.h>
#include <xf86drm.h>
#include <xf86drmMode.h>

#include <algorithm>
#include <iterator>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "ht_linux.h"
#include "ht_output.h"

namespace {

struct Buffer {
  uint32_t handle = 0, fb = 0, pitch = 0;
  uint64_t size = 0;
  uint8_t* map = nullptr;
};

// The mouse pointer: X outline, o filling.
constexpr const char* kArrow[] = {
    "X           ", "XX          ", "XoX         ", "XooX        ", "XoooX       ", "XooooX      ", "XoooooX     ",
    "XooooooX    ", "XoooooooX   ", "XooooooooX  ", "XoooooooooX ", "XooooooXXXXX", "XoooXooX    ", "XooXXooX    ",
    "XoX  XooX   ", "XX   XooX   ", "X     XooX  ", "      XooX  ", "       XX   "};
constexpr int kArrowScale = 2;  // a panel is looked at from further away than a monitor
constexpr int kPointerHideMs = 4000;

int open_input(const char* path, int flags, void*) {
  const int fd = open(path, flags | O_CLOEXEC);
  return fd < 0 ? -errno : fd;
}
void close_input(int fd, void*) { close(fd); }
const libinput_interface kInputInterface = {open_input, close_input};

class DrmOutput : public HtOutput {
 public:
  const char* name() const override { return "DRM"; }

  bool begin(int width, int height, const uint16_t* picture, std::mutex* guard) override {
    width_ = width;
    height_ = height;
    picture_ = picture;
    const char* wanted = getenv("HOMETILES_DRM_CARD");
    bool ok = false;
    if (wanted && *wanted) ok = open_card(wanted);
    for (int i = 0; !ok && !(wanted && *wanted) && i < 8; ++i) ok = open_card(("/dev/dri/card" + std::to_string(i)).c_str());
    if (!ok) return false;
    // A screen of another size shows the picture in its middle.
    off_x_ = (mode_.hdisplay - width_) / 2;
    off_y_ = (mode_.vdisplay - height_) / 2;
    direct_ = begin_direct();
    if (direct_) {
      guard_ = guard;
    } else {
      frame_.assign(static_cast<size_t>(width) * height, 0);
      if (!make_buffer(mode_.hdisplay, mode_.vdisplay, DRM_FORMAT_XRGB8888) ||
          drmModeSetCrtc(fd_, crtc_, buffer_.fb, 0, 0, &connector_, 1, &mode_) != 0) {
        fprintf(stderr, "[Linux] The screen mode could not be set: %s\n", strerror(errno));
        return false;
      }
    }
    drmVersion* driver = drmGetVersion(fd_);
    printf("[Linux] Screen %ux%u@%u, picture %dx%d, driver %s, %s\n", mode_.hdisplay, mode_.vdisplay, mode_.vrefresh, width_, height_,
           driver ? driver->name : "unknown", direct_ ? "direct" : "plain");
    if (driver) drmFreeVersion(driver);
    find_backlight();
    std::thread([this] { input_loop(); }).detach();
    return true;
  }

  void present(const uint32_t* frame, HtRect r) override {
    std::lock_guard<std::mutex> lock(mutex_);
    for (int y = r.y0; y < r.y1; ++y) {
      const size_t at = static_cast<size_t>(y) * width_ + r.x0;
      memcpy(frame_.data() + at, frame + at, static_cast<size_t>(r.x1 - r.x0) * 4);
    }
    put(r);
  }

  bool direct() const override { return direct_; }

  void show(HtRect r) override {
    std::lock_guard<std::mutex> lock(mutex_);
    put(r);
  }

  void dim(int level) override {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!direct_ || level == level_) return;
    if (set_level(level)) level_ = level;
  }

  bool touch(int& x, int& y) override { return pointer_.read(x, y); }

  bool backlight(int percent) override {
    if (backlight_.empty()) return false;
    FILE* f = fopen((backlight_ + "/brightness").c_str(), "we");
    if (!f) return false;
    const int value = percent <= 0 ? 0 : std::max(1, backlight_max_ * percent / 100);
    const bool ok = fprintf(f, "%d", value) > 0;
    return fclose(f) == 0 && ok;
  }

 private:
  bool open_card(const char* path) {
    const int fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) return false;
    uint64_t dumb = 0;
    drmModeRes* res = drmGetCap(fd, DRM_CAP_DUMB_BUFFER, &dumb) == 0 && dumb ? drmModeGetResources(fd) : nullptr;
    bool found = false;
    for (int i = 0; res && !found && i < res->count_connectors; ++i) {
      drmModeConnector* c = drmModeGetConnector(fd, res->connectors[i]);
      if (c && c->connection == DRM_MODE_CONNECTED && c->count_modes > 0) {
        mode_ = c->modes[best_mode(c)];
        connector_ = c->connector_id;
        for (int e = 0; !found && e < c->count_encoders; ++e) {
          drmModeEncoder* enc = drmModeGetEncoder(fd, c->encoders[e]);
          for (int k = 0; enc && !found && k < res->count_crtcs; ++k) if (enc->possible_crtcs & (1u << k)) { crtc_ = res->crtcs[k]; crtc_index_ = k; found = true; }
          if (enc) drmModeFreeEncoder(enc);
        }
      }
      if (c) drmModeFreeConnector(c);
    }
    if (res) drmModeFreeResources(res);
    if (found) fd_ = fd; else close(fd);
    return found;
  }

  // The screen's own mode whenever the picture fits in: in any other one a
  // monitor stretches it to its shape (a 16:9 monitor took 1280x800). Else the
  // picture's size, else the largest mode.
  int best_mode(const drmModeConnector* c) const {
    int own = 0, exact = -1, largest = 0;
    for (int m = c->count_modes - 1; m >= 0; --m) {
      const drmModeModeInfo& mode = c->modes[m];
      if (mode.type & DRM_MODE_TYPE_PREFERRED) own = m;
      if (mode.hdisplay == width_ && mode.vdisplay == height_) exact = m;
      if (mode.hdisplay * mode.vdisplay >= c->modes[largest].hdisplay * c->modes[largest].vdisplay) largest = m;
    }
    if (c->modes[own].hdisplay >= width_ && c->modes[own].vdisplay >= height_) return own;
    return exact >= 0 ? exact : largest;
  }

  // The id of an object's property, 0 without it.
  uint32_t property(uint32_t object, uint32_t type, const char* name, uint64_t* value = nullptr) const {
    uint32_t id = 0;
    drmModeObjectProperties* all = drmModeObjectGetProperties(fd_, object, type);
    for (uint32_t i = 0; all && !id && i < all->count_props; ++i) {
      drmModePropertyRes* p = drmModeGetProperty(fd_, all->props[i]);
      if (p && !strcmp(p->name, name)) { id = p->prop_id; if (value) *value = all->prop_values[i]; }
      if (p) drmModeFreeProperty(p);
    }
    if (all) drmModeFreeObjectProperties(all);
    return id;
  }

  // The brightness: the plane's opacity over the black of the screen (every
  // Raspberry Pi), else the screen's gamma table.
  bool set_level(int level) {
    if (alpha_) return drmModeObjectSetProperty(fd_, plane_, DRM_MODE_OBJECT_PLANE, alpha_, static_cast<uint64_t>(level) * 0xffff / 256) == 0;
    if (gamma_size_ < 2) return false;
    std::vector<uint16_t> ramp(static_cast<size_t>(gamma_size_));
    for (int i = 0; i < gamma_size_; ++i) ramp[static_cast<size_t>(i)] = static_cast<uint16_t>(int64_t{i} * 0xffff / (gamma_size_ - 1) * level / 256);
    return drmModeCrtcSetGamma(fd_, crtc_, static_cast<uint32_t>(gamma_size_), ramp.data(), ramp.data(), ramp.data()) == 0;
  }

  // The plane that carries the picture, when it can read RGB565.
  bool find_plane() {
    drmModePlaneRes* planes = drmModeGetPlaneResources(fd_);
    for (uint32_t i = 0; planes && !plane_ && i < planes->count_planes; ++i) {
      drmModePlane* p = drmModeGetPlane(fd_, planes->planes[i]);
      uint64_t type = DRM_PLANE_TYPE_OVERLAY;
      if (p && (p->possible_crtcs & (1u << crtc_index_))) {
        property(p->plane_id, DRM_MODE_OBJECT_PLANE, "type", &type);
        const bool takes = std::find(p->formats, p->formats + p->count_formats, uint32_t{DRM_FORMAT_RGB565}) != p->formats + p->count_formats;
        if (type == DRM_PLANE_TYPE_PRIMARY && takes) plane_ = p->plane_id;
      }
      if (p) drmModeFreePlane(p);
    }
    if (planes) drmModeFreePlaneResources(planes);
    alpha_ = plane_ ? property(plane_, DRM_MODE_OBJECT_PLANE, "alpha") : 0;
    if (drmModeCrtc* c = drmModeGetCrtc(fd_, crtc_)) { gamma_size_ = c->gamma_size; drmModeFreeCrtc(c); }
    return plane_ != 0;
  }

  bool begin_direct() {
    const char* plain = getenv("HOMETILES_DRM_PLAIN");
    if (plain && *plain == '1') return false;
    if (drmSetClientCap(fd_, DRM_CLIENT_CAP_UNIVERSAL_PLANES, 1) != 0 || drmSetClientCap(fd_, DRM_CLIENT_CAP_ATOMIC, 1) != 0) return false;
    if (!find_plane() || !make_buffer(width_, height_, DRM_FORMAT_RGB565)) { drop_buffer(); return false; }
    uint32_t mode_blob = 0;
    drmModeAtomicReq* request = drmModeAtomicAlloc();
    bool ok = request && drmModeCreatePropertyBlob(fd_, &mode_, sizeof(mode_), &mode_blob) == 0;
    const auto set = [&](uint32_t object, uint32_t type, const char* name, uint64_t value) {
      const uint32_t id = property(object, type, name);
      ok = ok && id && drmModeAtomicAddProperty(request, object, id, value) >= 0;
    };
    set(connector_, DRM_MODE_OBJECT_CONNECTOR, "CRTC_ID", crtc_);
    set(crtc_, DRM_MODE_OBJECT_CRTC, "MODE_ID", mode_blob);
    set(crtc_, DRM_MODE_OBJECT_CRTC, "ACTIVE", 1);
    set(plane_, DRM_MODE_OBJECT_PLANE, "FB_ID", buffer_.fb);
    set(plane_, DRM_MODE_OBJECT_PLANE, "CRTC_ID", crtc_);
    set(plane_, DRM_MODE_OBJECT_PLANE, "SRC_X", 0);
    set(plane_, DRM_MODE_OBJECT_PLANE, "SRC_Y", 0);
    set(plane_, DRM_MODE_OBJECT_PLANE, "SRC_W", static_cast<uint64_t>(width_) << 16);
    set(plane_, DRM_MODE_OBJECT_PLANE, "SRC_H", static_cast<uint64_t>(height_) << 16);
    set(plane_, DRM_MODE_OBJECT_PLANE, "CRTC_X", static_cast<uint64_t>(static_cast<int64_t>(off_x_)));
    set(plane_, DRM_MODE_OBJECT_PLANE, "CRTC_Y", static_cast<uint64_t>(static_cast<int64_t>(off_y_)));
    set(plane_, DRM_MODE_OBJECT_PLANE, "CRTC_W", width_);
    set(plane_, DRM_MODE_OBJECT_PLANE, "CRTC_H", height_);
    if (alpha_) set(plane_, DRM_MODE_OBJECT_PLANE, "alpha", 0xffff);
    ok = ok && drmModeAtomicCommit(fd_, request, DRM_MODE_ATOMIC_TEST_ONLY | DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr) == 0 &&
         drmModeAtomicCommit(fd_, request, DRM_MODE_ATOMIC_ALLOW_MODESET, nullptr) == 0;
    if (request) drmModeAtomicFree(request);
    if (mode_blob) drmModeDestroyPropertyBlob(fd_, mode_blob);
    ok = ok && set_level(256);
    if (!ok) drop_buffer();
    return ok;
  }

  void drop_buffer() {
    if (buffer_.map) munmap(buffer_.map, buffer_.size);
    if (buffer_.fb) drmModeRmFB(fd_, buffer_.fb);
    if (buffer_.handle) drmModeDestroyDumbBuffer(fd_, buffer_.handle);
    buffer_ = Buffer{};
  }

  bool make_buffer(uint32_t w, uint32_t h, uint32_t format) {
    uint64_t offset = 0;
    const uint32_t bits = format == DRM_FORMAT_RGB565 ? 16 : 32;
    if (drmModeCreateDumbBuffer(fd_, w, h, bits, 0, &buffer_.handle, &buffer_.pitch, &buffer_.size) != 0) return false;
    const uint32_t handles[4] = {buffer_.handle}, pitches[4] = {buffer_.pitch}, offsets[4] = {};
    if (drmModeAddFB2(fd_, w, h, format, handles, pitches, offsets, &buffer_.fb, 0) != 0) return false;
    if (drmModeMapDumbBuffer(fd_, buffer_.handle, &offset) != 0) return false;
    void* map = mmap(nullptr, buffer_.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd_, static_cast<off_t>(offset));
    if (map == MAP_FAILED) return false;
    buffer_.map = static_cast<uint8_t*>(map);
    memset(buffer_.map, 0, buffer_.size);
    return true;
  }

  // HomeTiles draws the pointer itself. The graphics chip could lay it over the
  // picture, but on a Raspberry Pi 3 little boxes showed while it moved (user
  // 2026-12-17), and this way it is the same on every screen.
  static constexpr int kPointerW = 12 * kArrowScale, kPointerH = static_cast<int>(std::size(kArrow)) * kArrowScale;

  // A part of the picture to the screen, with the pointer where it lies in it.
  // With mutex_ held, and the picture's guard when direct.
  void put(HtRect r) {
    if (direct_) put_as(picture_, HtRect{0, 0, width_, height_}, 0, 0, r, uint16_t{0}, uint16_t{0xffff});
    else put_as(frame_.data(), HtRect{-off_x_, -off_y_, mode_.hdisplay - off_x_, mode_.vdisplay - off_y_}, off_x_, off_y_, r, 0xff000000u, 0xffffffffu);
  }

  // `room`: what the buffer has place for, in the picture's coordinates.
  template <typename Pixel>
  void put_as(const Pixel* from, HtRect room, int off_x, int off_y, HtRect r, Pixel outline, Pixel filling) {
    const int x0 = std::max({r.x0, room.x0, 0}), y0 = std::max({r.y0, room.y0, 0});
    const int x1 = std::min({r.x1, width_, room.x1}), y1 = std::min({r.y1, height_, room.y1});
    if (x1 <= x0 || y1 <= y0) return;
    for (int y = y0; y < y1; ++y) {
      Pixel* to = reinterpret_cast<Pixel*>(buffer_.map + static_cast<size_t>(y + off_y) * buffer_.pitch) + off_x;
      memcpy(to + x0, from + static_cast<size_t>(y) * width_ + x0, static_cast<size_t>(x1 - x0) * sizeof(Pixel));
      const int row = y - pointer_y_;
      if (!pointer_on_ || row < 0 || row >= kPointerH) continue;
      const char* line = kArrow[row / kArrowScale];
      for (int x = std::max(x0, pointer_x_); x < std::min(x1, pointer_x_ + kPointerW); ++x) {
        const char c = line[(x - pointer_x_) / kArrowScale];
        if (c != ' ') to[x] = c == 'X' ? outline : filling;
      }
    }
    // Virtual graphics cards copy only what they are told changed; real ones
    // scan the memory and answer "not supported".
    if (needs_dirty_) {
      drmModeClip clip{static_cast<uint16_t>(x0 + off_x), static_cast<uint16_t>(y0 + off_y),
                       static_cast<uint16_t>(x1 + off_x), static_cast<uint16_t>(y1 + off_y)};
      if (drmModeDirtyFB(fd_, buffer_.fb, &clip, 1) != 0) {
        needs_dirty_ = false;
      }
    }
  }

  void show_pointer(bool on, int x, int y) {
    // Always the picture's guard first, like the panel that calls show().
    std::unique_lock<std::mutex> picture;
    if (guard_) picture = std::unique_lock<std::mutex>(*guard_);
    std::lock_guard<std::mutex> lock(mutex_);
    if (on == pointer_on_ && (!on || (x == pointer_x_ && y == pointer_y_))) return;
    const bool was = pointer_on_;
    const HtRect before{pointer_x_, pointer_y_, pointer_x_ + kPointerW, pointer_y_ + kPointerH};
    pointer_on_ = on;
    pointer_x_ = x;
    pointer_y_ = y;
    if (was) put(before);
    if (on) put(HtRect{x, y, x + kPointerW, y + kPointerH});
  }

  void find_backlight() {
    udev* u = udev_new();
    udev_enumerate* e = u ? udev_enumerate_new(u) : nullptr;
    if (e) {
      udev_enumerate_add_match_subsystem(e, "backlight");
      udev_enumerate_scan_devices(e);
      if (udev_list_entry* first = udev_enumerate_get_list_entry(e)) {
        const std::string dir = udev_list_entry_get_name(first);
        if (FILE* f = fopen((dir + "/max_brightness").c_str(), "re")) {
          if (fscanf(f, "%d", &backlight_max_) == 1 && backlight_max_ > 0) backlight_ = dir;
          fclose(f);
        }
      }
      udev_enumerate_unref(e);
    }
    if (u) udev_unref(u);
  }

  void input_loop() {
    udev* u = udev_new();
    libinput* li = u ? libinput_udev_create_context(&kInputInterface, nullptr, u) : nullptr;
    if (!li || libinput_udev_assign_seat(li, "seat0") != 0) {
      fprintf(stderr, "[Linux] No input: libinput found no seat (is udev running?)\n");
      return;
    }
    double x = width_ / 2.0, y = height_ / 2.0;
    bool down = false;
    int finger = -1;
    const auto place = [&](double sx, double sy) {
      x = std::clamp(sx - off_x_, 0.0, width_ - 1.0);
      y = std::clamp(sy - off_y_, 0.0, height_ - 1.0);
    };
    pollfd p{libinput_get_fd(li), POLLIN, 0};
    for (;;) {
      libinput_dispatch(li);
      while (libinput_event* ev = libinput_get_event(li)) {
        bool changed = true, mouse = false;
        switch (libinput_event_get_type(ev)) {
          case LIBINPUT_EVENT_POINTER_MOTION: {
            auto* e = libinput_event_get_pointer_event(ev);
            x = std::clamp(x + libinput_event_pointer_get_dx(e), 0.0, width_ - 1.0);
            y = std::clamp(y + libinput_event_pointer_get_dy(e), 0.0, height_ - 1.0);
            mouse = true;
            break;
          }
          case LIBINPUT_EVENT_POINTER_MOTION_ABSOLUTE: {
            auto* e = libinput_event_get_pointer_event(ev);
            place(libinput_event_pointer_get_absolute_x_transformed(e, mode_.hdisplay), libinput_event_pointer_get_absolute_y_transformed(e, mode_.vdisplay));
            mouse = true;
            break;
          }
          case LIBINPUT_EVENT_POINTER_BUTTON:
            down = libinput_event_pointer_get_button_state(libinput_event_get_pointer_event(ev)) == LIBINPUT_BUTTON_STATE_PRESSED;
            mouse = true;
            break;
          // The first finger is the pointer, like on the panels.
          case LIBINPUT_EVENT_TOUCH_DOWN:
          case LIBINPUT_EVENT_TOUCH_MOTION: {
            auto* e = libinput_event_get_touch_event(ev);
            const int slot = libinput_event_touch_get_seat_slot(e);
            if (finger < 0) finger = slot;
            if (slot != finger) { changed = false; break; }
            place(libinput_event_touch_get_x_transformed(e, mode_.hdisplay), libinput_event_touch_get_y_transformed(e, mode_.vdisplay));
            down = true;
            break;
          }
          case LIBINPUT_EVENT_TOUCH_UP:
          case LIBINPUT_EVENT_TOUCH_CANCEL:
            if (libinput_event_touch_get_seat_slot(libinput_event_get_touch_event(ev)) != finger) { changed = false; break; }
            finger = -1;
            down = false;
            break;
          case LIBINPUT_EVENT_DEVICE_ADDED: {
            libinput_device* d = libinput_event_get_device(ev);
            printf("[Linux] Input: %s%s%s\n", libinput_device_get_name(d),
                   libinput_device_has_capability(d, LIBINPUT_DEVICE_CAP_POINTER) ? ", mouse" : "",
                   libinput_device_has_capability(d, LIBINPUT_DEVICE_CAP_TOUCH) ? ", touch" : "");
            fflush(stdout);
            changed = false;
            break;
          }
          default: changed = false; break;
        }
        if (changed) {
          // Once each, for the report: the movement and the press arrived.
          static bool moved = false, pressed = false;
          if (!moved) { moved = true; ht_linux_mark("first movement of a mouse or finger"); }
          if (down && !pressed) { pressed = true; ht_linux_mark("first press"); }
          pointer_.set(static_cast<int>(x), static_cast<int>(y), down);
          // The mouse brings its pointer, a finger takes it away.
          show_pointer(mouse, static_cast<int>(x), static_cast<int>(y));
        }
        libinput_event_destroy(ev);
      }
      // A mouse that rests takes its pointer off the picture.
      if (poll(&p, 1, pointer_on_ ? kPointerHideMs : -1) == 0 && !down) show_pointer(false, pointer_x_, pointer_y_);
    }
  }

  int width_ = 0, height_ = 0, off_x_ = 0, off_y_ = 0, fd_ = -1;
  uint32_t connector_ = 0, crtc_ = 0, plane_ = 0, alpha_ = 0;
  int crtc_index_ = 0, gamma_size_ = 0, level_ = 256;
  bool direct_ = false;
  const uint16_t* picture_ = nullptr;
  std::mutex* guard_ = nullptr;  // set when direct, before the input thread starts
  drmModeModeInfo mode_{};
  Buffer buffer_;
  bool needs_dirty_ = true;
  std::mutex mutex_;              // the screen's buffer, frame_ and the pointer
  std::vector<uint32_t> frame_;  // plain: the picture without the pointer
  int pointer_x_ = 0, pointer_y_ = 0;
  bool pointer_on_ = false;      // written by the input thread only
  std::string backlight_;
  int backlight_max_ = 0;
  HtPointer pointer_;
};

}  // namespace

HtOutput* ht_output_drm() { static DrmOutput output; return &output; }
