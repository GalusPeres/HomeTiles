// The PC program's screen: a window (SDL3) that shows the panel's RGB565
// picture as it is, through the graphics card, and takes the mouse (or a
// touch screen) as the finger. HomeTiles draws in its loop task and only
// marks what changed; the main thread copies that part to the card and shows
// it. Dimming is the card's too: the picture is multiplied, never converted.
// At the start the window has the panel's pixels one to one, as far as the
// screen allows; it can be resized, the picture keeps its shape. With the
// upright layout the window stands upright: the card turns the picture, and
// the mouse is turned back into it.
#include <SDL3/SDL.h>
// Our own main() (main_desktop.cpp): SDL only needs to be told so.
#define SDL_MAIN_HANDLED
#include <SDL3/SDL_main.h>

#include <stdio.h>

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

#include "ht_desktop.h"
#include "ht_output.h"

namespace {

SDL_Window* g_window = nullptr;
SDL_Renderer* g_renderer = nullptr;
SDL_Texture* g_texture = nullptr;
int g_width = 0, g_height = 0;
Uint32 g_frame_event = 0;
// Window units per picture pixel: the size the user gave the window, and the
// size it has after fitting a turned window into the screen. Main thread.
double g_wanted_scale = 1.0, g_fitted_scale = 1.0;

// Window units per pixel of the picture as seen (w x h), letterboxed.
double window_scale(int w, int h) {
  int ww = 0, wh = 0;
  SDL_GetWindowSize(g_window, &ww, &wh);
  return std::min(static_cast<double>(ww) / w, static_cast<double>(wh) / h);
}

// The window for a picture of w x h as seen, at `scale` units per pixel, made
// smaller where the screen has no room; around `center` when one is given.
void size_window(int w, int h, double scale, const SDL_Point* center) {
  double want_w = w * scale, want_h = h * scale;
  SDL_Rect room{};
  const bool have_room = SDL_GetDisplayUsableBounds(SDL_GetDisplayForWindow(g_window), &room) && room.w > 0 && room.h > 0;
  if (have_room) {
    // Room for the title bar and frame.
    const double fit = std::min({1.0, room.w * 0.95 / want_w, (room.h - 60) * 0.95 / want_h});
    want_w *= fit;
    want_h *= fit;
  }
  g_fitted_scale = want_w / w;
  const int nw = static_cast<int>(want_w + 0.5), nh = static_cast<int>(want_h + 0.5);
  SDL_SetWindowMinimumSize(g_window, std::max(160, w / 4), std::max(100, h / 4));
  SDL_SetWindowSize(g_window, nw, nh);
  if (!center) return;
  int x = center->x - nw / 2, y = center->y - nh / 2;
  if (have_room) {
    x = std::clamp(x, room.x, std::max(room.x, room.x + room.w - nw));
    y = std::clamp(y, room.y + 30, std::max(room.y + 30, room.y + room.h - nh));
  }
  SDL_SetWindowPosition(g_window, x, y);
}

class WindowOutput : public HtOutput {
 public:
  const char* name() const override { return "a window"; }

  bool begin(int width, int height, const uint16_t* picture, std::mutex* guard) override {
    if (!g_window || width != g_width || height != g_height) return false;
    picture_ = picture;
    guard_ = guard;
    return true;
  }

  bool direct() const override { return true; }

  // With the guard held.
  void show(HtRect r) override {
    if (dirty_.empty()) dirty_ = r;
    else dirty_ = HtRect{std::min(dirty_.x0, r.x0), std::min(dirty_.y0, r.y0), std::max(dirty_.x1, r.x1), std::max(dirty_.y1, r.y1)};
    wake();
  }
  void dim(int level) override { level_ = level; wake(); }
  void present(const uint32_t*, HtRect) override {}
  bool touch(int& x, int& y) override { return pointer_.read(x, y); }
  void turned(bool upright) override { upright_wanted_ = upright; wake(); }
  // One picture asks for the next one (draw()); this is the first.
  bool pages_move() override { wake(); return true; }

  void press(int x, int y, bool down) { pointer_.set(x, y, down); }
  // Main thread: the window stands upright.
  bool upright() const { return upright_; }

  // Main thread: the changed part to the card, then the whole window.
  void draw() {
    pending_ = false;
    if (upright_wanted_ != upright_) stand(upright_wanted_);
    const bool moving = ht_panel_picture_due();
    int level = 256;
    if (guard_) {
      std::lock_guard<std::mutex> lock(*guard_);
      level = level_;
      if (!dirty_.empty()) {
        const SDL_Rect area{dirty_.x0, dirty_.y0, dirty_.x1 - dirty_.x0, dirty_.y1 - dirty_.y0};
        SDL_UpdateTexture(g_texture, &area, picture_ + static_cast<size_t>(dirty_.y0) * g_width + dirty_.x0, g_width * 2);
        dirty_ = HtRect{};
      }
    }
    const Uint8 c = static_cast<Uint8>(std::clamp(level, 0, 256) * 255 / 256);
    SDL_SetTextureColorMod(g_texture, c, c, c);
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
    if (!upright_) SDL_RenderTexture(g_renderer, g_texture, nullptr, nullptr);
    else {
      // The landscape picture a quarter clockwise around the upright area's
      // centre: the UI's top, at the picture's left edge, comes to the top.
      const SDL_FRect area{(g_height - g_width) / 2.0f, (g_width - g_height) / 2.0f, static_cast<float>(g_width),
                           static_cast<float>(g_height)};
      SDL_RenderTextureRotated(g_renderer, g_texture, nullptr, &area, 90.0, nullptr, SDL_FLIP_NONE);
    }
    SDL_RenderPresent(g_renderer);
    if (!moving) return;
    // The screen's own pace; a renderer that does not wait for it gets one.
    const Uint64 now = SDL_GetTicks();
    if (now - moved_ms_ < 6) SDL_Delay(8);
    moved_ms_ = SDL_GetTicks();
    wake();
  }

 private:
  // The window turns like the panel: its sides swap, the picture keeps the
  // size the user gave it, as far as the screen has room.
  void stand(bool upright) {
    const int w = upright ? g_height : g_width, h = upright ? g_width : g_height;  // as seen
    upright_ = upright;
    SDL_SetRenderLogicalPresentation(g_renderer, w, h, SDL_LOGICAL_PRESENTATION_LETTERBOX);
    printf("[Desktop] The window stands %s\n", upright ? "upright" : "as before");
    if (SDL_GetWindowFlags(g_window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN)) return;
    int x = 0, y = 0, ww = 0, wh = 0;
    SDL_GetWindowPosition(g_window, &x, &y);
    SDL_GetWindowSize(g_window, &ww, &wh);
    const SDL_Point center{x + ww / 2, y + wh / 2};
    size_window(w, h, g_wanted_scale, &center);
  }

  void wake() {
    if (pending_.exchange(true)) return;
    SDL_Event e{};
    e.type = g_frame_event;
    SDL_PushEvent(&e);
  }

  const uint16_t* picture_ = nullptr;
  std::mutex* guard_ = nullptr;
  HtRect dirty_;
  int level_ = 256;
  std::atomic<bool> pending_{false};
  std::atomic<bool> upright_wanted_{false};
  bool upright_ = false;
  Uint64 moved_ms_ = 0;
  HtPointer pointer_;
};

WindowOutput g_output;

// A mouse position in the picture's pixels, kept inside it. Upright, the
// window's point (x, y) is the picture's (y, height - 1 - x).
void to_picture(SDL_Event& e, float& x, float& y) {
  SDL_ConvertEventToRenderCoordinates(g_renderer, &e);
  if (!g_output.upright()) {
    x = std::clamp(x, 0.0f, static_cast<float>(g_width - 1));
    y = std::clamp(y, 0.0f, static_cast<float>(g_height - 1));
    return;
  }
  const float seen_x = std::clamp(x, 0.0f, static_cast<float>(g_height - 1));
  const float seen_y = std::clamp(y, 0.0f, static_cast<float>(g_width - 1));
  x = seen_y;
  y = static_cast<float>(g_height - 1) - seen_x;
}

// The user's own size for the window: kept when the window turns.
void window_resized() {
  if (SDL_GetWindowFlags(g_window) & (SDL_WINDOW_MAXIMIZED | SDL_WINDOW_FULLSCREEN | SDL_WINDOW_MINIMIZED)) return;
  const bool upright = g_output.upright();
  const double scale = window_scale(upright ? g_height : g_width, upright ? g_width : g_height);
  if (std::abs(scale - g_fitted_scale) > 0.01) g_wanted_scale = g_fitted_scale = scale;
}

}  // namespace

HtOutput* ht_output_window() { return &g_output; }

bool ht_window_open(int width, int height, const char* title) {
  SDL_SetMainReady();
  SDL_SetHint(SDL_HINT_APP_NAME, "HomeTiles");
  // The window and the taskbar show the program's own icon (resource 1).
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, "1");
  SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, "1");
  if (!SDL_Init(SDL_INIT_VIDEO)) {
    printf("[Desktop] No window: %s\n", SDL_GetError());
    return false;
  }
  g_width = width;
  g_height = height;
  g_window = SDL_CreateWindow(title, width, height, SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY);
  if (!g_window) {
    printf("[Desktop] No window: %s\n", SDL_GetError());
    return false;
  }
  // The panel's pixels one to one: the window's size in its own units for
  // width x height pixels, smaller where the screen has no room for that.
  int w = 0, h = 0, pw = 0, ph = 0;
  SDL_GetWindowSize(g_window, &w, &h);
  SDL_GetWindowSizeInPixels(g_window, &pw, &ph);
  g_wanted_scale = pw > 0 ? static_cast<double>(w) / pw : 1.0;
  size_window(width, height, g_wanted_scale, nullptr);
  SDL_SetWindowPosition(g_window, SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED);
  g_renderer = SDL_CreateRenderer(g_window, nullptr);
  if (!g_renderer) {
    printf("[Desktop] No renderer: %s\n", SDL_GetError());
    return false;
  }
  SDL_SetRenderVSync(g_renderer, 1);
  SDL_SetRenderLogicalPresentation(g_renderer, width, height, SDL_LOGICAL_PRESENTATION_LETTERBOX);
  g_texture = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_RGB565, SDL_TEXTUREACCESS_STREAMING, width, height);
  if (!g_texture) {
    printf("[Desktop] No picture on the graphics card: %s\n", SDL_GetError());
    return false;
  }
  SDL_SetTextureScaleMode(g_texture, SDL_SCALEMODE_LINEAR);
  g_frame_event = SDL_RegisterEvents(1);
  // Black until HomeTiles draws, like a panel's screen.
  SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
  SDL_RenderClear(g_renderer);
  SDL_RenderPresent(g_renderer);
  SDL_ShowWindow(g_window);
  printf("[Desktop] Window %dx%d for a %dx%d picture, drawn by %s\n", static_cast<int>(width * g_fitted_scale + 0.5),
          static_cast<int>(height * g_fitted_scale + 0.5), width, height, SDL_GetRendererName(g_renderer));
  return true;
}

void ht_window_run() {
  bool down = false;
  for (;;) {
    SDL_Event e;
    if (!SDL_WaitEvent(&e)) continue;
    bool draw = false;
    do {
      switch (e.type) {
        case SDL_EVENT_QUIT:
          return;
        case SDL_EVENT_MOUSE_BUTTON_DOWN:
        case SDL_EVENT_MOUSE_BUTTON_UP:
          if (e.button.button == SDL_BUTTON_LEFT) {
            down = e.type == SDL_EVENT_MOUSE_BUTTON_DOWN;
            to_picture(e, e.button.x, e.button.y);
            g_output.press(static_cast<int>(e.button.x), static_cast<int>(e.button.y), down);
          }
          break;
        case SDL_EVENT_MOUSE_MOTION:
          if (down) {
            to_picture(e, e.motion.x, e.motion.y);
            g_output.press(static_cast<int>(e.motion.x), static_cast<int>(e.motion.y), true);
          }
          break;
        case SDL_EVENT_WINDOW_RESIZED:
          window_resized();
          draw = true;
          break;
        case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
        case SDL_EVENT_WINDOW_EXPOSED:
        case SDL_EVENT_WINDOW_RESTORED:
          draw = true;
          break;
        default:
          if (e.type == g_frame_event) draw = true;
      }
    } while (SDL_PollEvent(&e));
    if (draw) g_output.draw();
  }
}
