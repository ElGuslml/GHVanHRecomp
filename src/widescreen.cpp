// ghvanhalen - ultrawide displays (see widescreen.h).

#include "widescreen.h"

#include <imgui.h>
#include <native_x_renderer/native_x_renderer.h>
#include <rex/cvar.h>
#include <rex/logging.h>
#include <rex/ppc/context.h>
#include <rex/system/kernel_state.h>
#include <rex/system/xmemory.h>
#include <rex/ui/imgui_dialog.h>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cmath>
#include <cstring>

REXCVAR_DEFINE_BOOL(ghvanhalen_menu_bars, true, "GHVanHalen",
                    "With ultrawide: black bars at the sides outside a song (the menus, the loading screens and the "
                    "videos were made for 16:9); in a song the stage fills the screen");
REXCVAR_DEFINE_BOOL(ghvanhalen_ultrawide, false, "GHVanHalen",
                    "Ultrawide on the Xenos path: the game's 3D views see as much more at the sides as the window is "
                    "wider than 16:9 (anamorphic, the presenter stretches the 1280x720 image; needs "
                    "present_letterbox = false). With NativeXRenderer, native_x_renderer_fill_screen does this instead");
REXCVAR_DEFINE_BOOL(ghvanhalen_ultrawide_overlays, true, "GHVanHalen",
                    "With ultrawide, in a song: a 2D overlay over the whole screen (the red border while the band is "
                    "failing) covers the whole width; false = kept at 16:9 in the center with the HUD");
REXCVAR_DEFINE_BOOL(ghvanhalen_ultrawide_hud, true, "GHVanHalen",
                    "With ghvanhalen_ultrawide: keep the HUD, the menus and the videos at 16:9 in the center "
                    "(false = stretched)");

namespace ghvanhalen {
namespace {

constexpr double kGuestAspect = 16.0 / 9.0;

// Factor the 16:9 views are widened by (1 = unchanged).
std::atomic<double> g_aspect_factor{1.0};

uint8_t* GuestBase() {
  auto* kernel = rex::system::kernel_state();
  return kernel && kernel->memory() ? kernel->memory()->virtual_membase() : nullptr;
}

// When the note highway's board and a picture element (GHVanHalenElementQuadHook) were last drawn (steady clock ticks,
// 0 if never). The board is drawn in every frame of a song from its first frame (the band's intro included) and while
// it is paused, and never in the menus (run 264). The song's first frames run under the end of its loading screen
// (run 266), a picture element, which a song and its pause menu never draw (run 269).
std::atomic<int64_t> g_highway_drawn{0};
std::atomic<int64_t> g_picture_drawn{0};

bool DrawnRecently(const std::atomic<int64_t>& mark) {
  int64_t last = mark.load(std::memory_order_relaxed);
  auto now = std::chrono::steady_clock::now().time_since_epoch();
  return last != 0 && now.count() - last <
                          std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::milliseconds(250)).count();
}

bool InSong() { return DrawnRecently(g_highway_drawn) && !DrawnRecently(g_picture_drawn); }

// Black over the sides of the image, where the 2D layer is not (the 16:9 area in the middle, as wide as the image over
// the factor), while no song is drawn. The background draw list: under any dialog (the achievements' toasts).
class MenuBarsDialog : public rex::ui::ImGuiDialog {
 public:
  explicit MenuBarsDialog(rex::ui::ImGuiDrawer* drawer) : ImGuiDialog(drawer) {}
  bool WantsContinuousPaint() override { return false; }

 protected:
  void OnDraw(ImGuiIO& io) override {
    double factor = g_aspect_factor.load(std::memory_order_relaxed);
    if (factor <= 1.0 || !REXCVAR_GET(ghvanhalen_menu_bars) || InSong()) {
      return;
    }
    // The image as the presentation places it: as wide as the factor says, as large as fits the window (NativeXRenderer
    // may draw another aspect ratio than the window's, native_x_renderer_aspect, with bars of its own); the bars cover
    // everything beside its 16:9 middle.
    float width = io.DisplaySize.x, height = io.DisplaySize.y;
    double image_height = std::min(double(height), double(width) / (kGuestAspect * factor));
    float bar = std::floor(float((double(width) - image_height * kGuestAspect) * 0.5));
    if (bar <= 0.0f) {
      return;
    }
    ImDrawList* draw = ImGui::GetBackgroundDrawList();
    draw->AddRectFilled(ImVec2(0.0f, 0.0f), ImVec2(bar, height), IM_COL32(0, 0, 0, 255));
    draw->AddRectFilled(ImVec2(width - bar, 0.0f), ImVec2(width, height), IM_COL32(0, 0, 0, 255));
  }
};

}  // namespace

bool SongShown() { return DrawnRecently(g_highway_drawn); }

bool LoadingShown() {
  const uint8_t* base = GuestBase();
  return base && base[0x82BFC6D0] != 0;
}

void SetOutputSize(uint32_t width, uint32_t height) {
  double factor = 1.0;
  if (native_x_renderer::Renders()) {
    // NativeXRenderer renders at the output's aspect ratio when it fills it (the profile says these hooks widen the
    // cameras): the hooks follow its factor, whatever ghvanhalen_ultrawide says. They handle wider outputs only.
    double native = native_x_renderer::AspectFactor();
    if (native > 1.0) {
      factor = native;
    } else if (native < 1.0) {
      static std::atomic<bool> warned{false};
      if (!warned.exchange(true)) {
        REXLOG_WARN("[ultrawide] NativeXRenderer fills an output taller than 16:9 ({:.4f}); the game's hooks only "
                    "widen views, so the image is stretched vertically (native_x_renderer_fill_screen = false "
                    "keeps 16:9 with bars)",
                    native);
      }
    }
  } else if (REXCVAR_GET(ghvanhalen_ultrawide) && width > 0 && height > 0) {
    double aspect = double(width) / double(height);
    if (aspect > kGuestAspect) {
      factor = aspect / kGuestAspect;
    }
  }
  if (g_aspect_factor.exchange(factor) != factor) {
    REXLOG_INFO("[ultrawide] output {}x{}: aspect factor {:.4f}", width, height, factor);
  }
}

std::unique_ptr<rex::ui::ImGuiDialog> CreateMenuBars(rex::ui::ImGuiDrawer* drawer) {
  return drawer ? std::make_unique<MenuBarsDialog>(drawer) : nullptr;
}

}  // namespace ghvanhalen

namespace {

float LoadFloat(const uint8_t* base, uint32_t address) {
  uint32_t bits;
  std::memcpy(&bits, base + address, 4);
  bits = __builtin_bswap32(bits);
  float value;
  std::memcpy(&value, &bits, 4);
  return value;
}

void StoreFloat(uint8_t* base, uint32_t address, float value) {
  uint32_t bits;
  std::memcpy(&bits, &value, 4);
  bits = __builtin_bswap32(bits);
  std::memcpy(base + address, &bits, 4);
}

uint32_t LoadWord(const uint8_t* base, uint32_t address) {
  uint32_t value;
  std::memcpy(&value, base + address, 4);
  return __builtin_bswap32(value);
}

void StoreWord(uint8_t* base, uint32_t address, uint32_t value) {
  value = __builtin_bswap32(value);
  std::memcpy(base + address, &value, 4);
}

}  // namespace

namespace {

// The D3D device ([0x82AC13F4], the renderer block 0x82AC0B00 + 2292) and the fields the hooks read: render target 0
// (+12448), a surface's size (+36: width - 1 in bits 18-31, height - 1 in bits 3-17), and what BeginVertices saved for
// the inline draw that EndVertices commits: its vertex data (+13448) and its size in dwords (+13456).
constexpr uint32_t kDevicePointer = 0x82AC13F4;
constexpr uint32_t kRenderTarget0 = 12448;
constexpr uint32_t kVsConstants = 1920;  // VS float constants, c0 first
constexpr uint32_t kSurfaceSize = 36;
constexpr uint32_t kInlineVertexData = 13448;
constexpr uint32_t kInlineVertexDwords = 13456;

// The factor the 2D layer is narrowed by, or 1 when it is not: ultrawide on, its HUD option on, and the draw going to
// the screen (render target 0 of 1280x720), not to a texture.
double NarrowFactor(const uint8_t* base) {
  double factor = ghvanhalen::g_aspect_factor.load(std::memory_order_relaxed);
  if (factor == 1.0 || !REXCVAR_GET(ghvanhalen_ultrawide_hud) || !base) {
    return 1.0;
  }
  uint32_t device = LoadWord(base, kDevicePointer);
  uint32_t surface = device ? LoadWord(base, device + kRenderTarget0) : 0;
  if (!surface) {
    return 1.0;
  }
  uint32_t size = LoadWord(base, surface + kSurfaceSize);
  uint32_t width = ((size >> 18) & 0x3FFF) + 1, height = ((size >> 3) & 0x7FFF) + 1;
  return width == 1280 && height == 720 ? factor : 1.0;
}

// The vertices' x (the first float of each, in pixels of the 1280x720 canvas) narrowed around the center.
// Whether the vertices (x and y the first two floats of each, pixels of the 1280x720 canvas) are a piece of an
// overlay of the whole screen: at least a quarter of the canvas (half its width and half its height) reaching one of
// its sides and its top or bottom (GH5's rule: its red border is four such quarters, or one quad over the canvas).
bool ScreenOverlayPiece(const uint8_t* base, uint32_t data, uint32_t count, uint32_t stride) {
  float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f;
  for (uint32_t i = 0; i < count; ++i) {
    const float x = LoadFloat(base, data + i * stride), y = LoadFloat(base, data + i * stride + 4);
    x0 = std::min(x0, x);
    x1 = std::max(x1, x);
    y0 = std::min(y0, y);
    y1 = std::max(y1, y);
  }
  return (x0 <= 0.5f || x1 >= 1279.5f) && (y0 <= 0.5f || y1 >= 719.5f) && x1 - x0 >= 639.5f && y1 - y0 >= 359.5f;
}

void NarrowVertices(uint8_t* base, double factor, uint32_t data, uint32_t count, uint32_t stride) {
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) {
    REXLOG_INFO("[ultrawide] 2D layer kept at 16:9 in the center ({:.4f})", factor);
  }
  for (uint32_t i = 0; i < count; ++i) {
    uint32_t x = data + i * stride;
    StoreFloat(base, x, float(640.0 + (LoadFloat(base, x) - 640.0) / factor));
  }
}

}  // namespace

// The screen elements (the menus, the HUD, the note highway and its notes, the text) are drawn in pixels of a 1280x720
// canvas. Their vertices are narrowed around the center just before they are drawn, so the whole 2D layer stays 16:9 in
// the middle of the stretched image, whatever its positions came from: the note highway's gems and its dark backdrop
// are placed by the highway's own code, not through root_window, and narrowing root_window left them stretched.
//
// [[midasm_hook]] at 0x82437190 in sub_82436F78, a sprite's quad: r6 = its 4 vertices (0x82C01F60), r7 = their stride
// (28 or 36), before DrawVerticesUP.
// In a song a sprite that is a piece of an overlay of the whole screen (the red border while the band is failing) is
// left as it is, so the overlay is stretched over the whole width instead of a red frame around the middle 16:9
// (ghvanhalen_ultrawide_overlays; GH Metallica's, GH5's and GH Warriors of Rock's fix).
void GHVanHalenSpriteHook(PPCRegister& r6, PPCRegister& r7) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor == 1.0) {
    return;
  }
  if (REXCVAR_GET(ghvanhalen_ultrawide_overlays) && ghvanhalen::SongShown() &&
      ScreenOverlayPiece(base, r6.u32, 4, r7.u32)) {
    static std::atomic<bool> logged{false};
    if (!logged.exchange(true)) {
      REXLOG_INFO("[ultrawide] a song's overlays over the whole screen cover the whole width");
    }
    return;
  }
  NarrowVertices(base, factor, r6.u32, 4, r7.u32);
}

// [[midasm_hook]] at 0x8247ACD0 in sub_8247A7E0, another screen element's quad (drawn by sub_8247AE28 for the loading
// screen's layers, sub_824D5880, and for some menus' pictures, sub_82458A70): r6 = its 4 vertices (28 bytes each, x
// first), r7 = their stride, before DrawVerticesUP. Without it the loading screen was stretched over the whole screen.
// While such pictures are drawn a song does not count as one for the bars (InSong): its loading screen gets them.
void GHVanHalenElementQuadHook(PPCRegister& r6, PPCRegister& r7) {
  ghvanhalen::g_picture_drawn.store(std::chrono::steady_clock::now().time_since_epoch().count(),
                                     std::memory_order_relaxed);
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor != 1.0) {
    NarrowVertices(base, factor, r6.u32, 4, r7.u32);
  }
}

// [[midasm_hook]] at 0x821C947C in sub_821C9330, a 2D particle (the sparks of a hit note at the strike line): r5 = its
// 4 vertices (a quad list), r6 = their data (20 bytes each, x first, pixels of the 1280x720 canvas), r7 = the stride,
// before DrawVerticesUP. Drawn only when notes are hit; left as they were, they sat outside their lanes (the green
// one's to the left).
void GHVanHalenParticleHook(PPCRegister& r5, PPCRegister& r6, PPCRegister& r7) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor != 1.0) {
    NarrowVertices(base, factor, r6.u32, r5.u32, r7.u32);
  }
}

// [[midasm_hook]] at 0x82469F70 in sub_82469E98, a batch of quads (the text): r5 = the vertex count, r6 = the vertices
// (0x82C49B60), r7 = their stride, before DrawVerticesUP.
void GHVanHalenSpriteBatchHook(PPCRegister& r5, PPCRegister& r6, PPCRegister& r7) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor != 1.0) {
    NarrowVertices(base, factor, r6.u32, r5.u32, r7.u32);
  }
}

// [[midasm_hook]] at 0x82435F9C in sub_82435E38, a screen element's clip window (used by the text and the sprites of
// elements that scroll or roll, as the star rating's number in the score box): r4 = its rectangle {x1, y1, x2, y2}
// (ints, pixels of the 1280x720 target), before SetScissorRect. The vertices it clips are narrowed around the center,
// so the rectangle is narrowed as well; left as it was, it cut away what moved out of it (a small window, as the
// star's number, showed nothing).
void GHVanHalenClipWindowHook(PPCRegister& r4) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor == 1.0) {
    return;
  }
  // The engine clamps the window to the target: one wholly off the screen arrives empty (1279 to 1279) and stays so.
  int32_t x1 = int32_t(LoadWord(base, r4.u32)), x2 = int32_t(LoadWord(base, r4.u32 + 8));
  int32_t n1 = int32_t(std::floor(640.0 + (x1 - 640.0) / factor));
  int32_t n2 = x2 > x1 ? int32_t(std::ceil(640.0 + (x2 - 640.0) / factor)) : n1;
  StoreWord(base, r4.u32, uint32_t(n1));
  StoreWord(base, r4.u32 + 8, uint32_t(n2));
}

// [[midasm_hook]] at 0x821C73AC in sub_821C68E8, a sustained note's tail (a triangle strip, before DrawVerticesUP: r5 =
// the vertex count, r6 = the vertices at 0x82A2E2C0, 24 bytes each, built by sub_821C4DE8). Its vertices are in the
// lane's own space (x: half its width, from 5 at the far end to 21 at the strike line; y: along the highway), and its
// vertex shader places them on the canvas with VS constant c0, which sub_821C68E8 writes for each tail just before:
// x = c0.x (the lane's x at the far end) + x + c0.w (the lane's x from there to the strike line) * c0.z * (y - c0.y).
// Narrowing that x around the center: the vertices' x divided by the factor, c0.x moved toward 640, c0.w divided.
void GHVanHalenTailHook(PPCRegister& r5, PPCRegister& r6, PPCRegister& r7) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor == 1.0) {
    return;
  }
  for (uint32_t i = 0; i < r5.u32; ++i) {
    uint32_t x = r6.u32 + i * r7.u32;
    StoreFloat(base, x, float(LoadFloat(base, x) / factor));
  }
  uint32_t c0 = LoadWord(base, kDevicePointer) + kVsConstants;
  StoreFloat(base, c0, float(640.0 + (LoadFloat(base, c0) - 640.0) / factor));
  StoreFloat(base, c0 + 12, float(LoadFloat(base, c0 + 12) / factor));
}

// [[midasm_hook]] at 0x821C8A14 in sub_821C82E8, the trail that joins tap notes (guitartaptrailcontrolpoints): r1 = its
// stack (GH Metallica's 0x821B70DC in sub_821B69B0; the same code, a device field at another offset before it). Each
// control point ({x, y} of a tap gem's screen element, pixels of the 1280x720 canvas) is copied to r1 + 544 (the first
// once more before them, the last repeated after them, up to 34 more), and the vertex shader draws the curve from 34 of
// them at a time. The gems are narrowed when drawn (the sprite hooks), their positions are not: the trail stayed where
// the gems would be unnarrowed, beside its highway. Each point's x narrowed once here, after the copies are made and
// before the first batch.
void GHVanHalenTapTrailHook(PPCRegister& r1) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor == 1.0) {
    return;
  }
  // guitartaptrailcontrolpointcount, as sub_821C82E8 kept it ([0x82843150]); the batches read up to 31 * ((n - 1) /
  // 34) + 33 < n + 34 points.
  constexpr uint32_t kTapTrailPointCount = 0x82843150;
  constexpr uint32_t kPoints = 544;
  int32_t count = int32_t(LoadWord(base, kTapTrailPointCount));
  if (count <= 0 || count > 256) {
    return;
  }
  for (int32_t i = 0; i < count + 34; ++i) {
    uint32_t x = r1.u32 + kPoints + uint32_t(i) * 16;
    StoreFloat(base, x, float(640.0 + (LoadFloat(base, x) - 640.0) / factor));
  }
}

// The vocal highway's wave (the singer's pitch line behind the moving ball, thicker and colored where the singing hits):
// sub_821C7800 (GH Metallica's sub_821B5EC8, the same code) draws vocalhighwaywaveprops as the tap trail is drawn. Its
// controlpoints ({x, y, z, w}, x in pixels of the 1280x720 canvas) are copied to 0x82A3DB60 (the first once more before
// them, the last repeated after them, their count at [0x82843148]); their segments' lengths place wavefadestart /
// wavefadeend; then each batch of 34 goes to the vertex shader (sub_821D1E80) for a fixed strip of up to 558 vertices
// (DrawVerticesUP at 0x821C8244). currx, the now line's x where the wave ends, goes into m_splineendpoints and the
// pass's constants. The ball and the notes are narrowed when drawn (the sprite hooks), the wave was not: at 21:9 it
// ended left of the ball, the farther the more (players of every Guitar Hero; Gustavo's screenshots of GH Metallica,
// 2026-11-27). Narrowed here like the tap trail.
//
// [[midasm_hook]] at 0x821C7FE8 in sub_821C7800 (b 0x821C7FF8, only when the props have currx): f31 = currx.
void GHVanHalenVocalWaveEndHook(PPCRegister& f31) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor != 1.0) {
    f31.f64 = double(float(640.0 + (f31.f64 - 640.0) / factor));
  }
}

// [[midasm_hook]] at 0x821C808C in sub_821C7800 (lwz r11,12616(r18), before the batches; the lengths and the fades
// already measured on the canvas): r28 = the copied points (0x82A3DB60). The batches read up to 31 * ((n - 1) / 34) + 33
// < n + 34 points, each x narrowed once.
void GHVanHalenVocalWaveHook(PPCRegister& r28) {
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor == 1.0) {
    return;
  }
  constexpr uint32_t kVocalWavePointCount = 0x82843148;
  int32_t count = int32_t(LoadWord(base, kVocalWavePointCount));
  if (count <= 0 || count > 256) {
    return;
  }
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) {
    REXLOG_INFO("[ultrawide] the vocal highway's wave narrowed with the 2D layer ({} points)", count);
  }
  for (int32_t i = 0; i < count + 34; ++i) {
    uint32_t x = r28.u32 + uint32_t(i) * 16;
    StoreFloat(base, x, float(640.0 + (LoadFloat(base, x) - 640.0) / factor));
  }
}

// [[midasm_hook]] at 0x821C4DD0 in sub_821C4810, a sprite drawn as a grid of quads (the highway's board): r3 = the
// device, before EndVertices; the vertices BeginVertices handed out are 20 bytes each (x, y, color, u, v).
void GHVanHalenMeshSpriteHook(PPCRegister& r3) {
  ghvanhalen::g_highway_drawn.store(std::chrono::steady_clock::now().time_since_epoch().count(),
                                     std::memory_order_relaxed);
  uint8_t* base = ghvanhalen::GuestBase();
  double factor = NarrowFactor(base);
  if (factor != 1.0) {
    uint32_t data = LoadWord(base, r3.u32 + kInlineVertexData);
    uint32_t dwords = LoadWord(base, r3.u32 + kInlineVertexDwords);
    NarrowVertices(base, factor, data, dwords / 5, 20);
  }
}

// [[midasm_hook]] at the entry of sub_823688F8, which builds a perspective projection from its frustum at the near
// plane (f1, f2 = left, right; f3, f4 = bottom, top; the row-vector convention). Its callers (the views of
// sub_82419D50 and sub_824ACDC8, among others) take the frustum's width from the camera's horizontal field of view and
// its height from the view's aspect ratio, its size (1280x720 for the screen's views): a wider screen would just
// stretch it. A 16:9 frustum is widened by the factor (Hor+: the vertical field of view kept, more seen at the sides),
// the same narrowing the 2D layer gets in the stretched image, so 3D drawn to match it (the note highway's depth mask)
// still matches. Other shapes (the crowd's impostors, 1:2) are left alone.
void GHVanHalenFrustumHook(PPCRegister& f1, PPCRegister& f2, PPCRegister& f3, PPCRegister& f4) {
  double factor = ghvanhalen::g_aspect_factor.load(std::memory_order_relaxed);
  double height = std::fabs(f4.f64 - f3.f64);
  if (factor == 1.0 || height == 0.0) {
    return;
  }
  double aspect = std::fabs(f2.f64 - f1.f64) / height;
  if (aspect < 1.70 || aspect > 1.86) {
    return;
  }
  static std::atomic<bool> logged{false};
  if (!logged.exchange(true)) {
    REXLOG_INFO("[ultrawide] 3D views widened ({:.4f})", factor);
  }
  f1.f64 *= factor;
  f2.f64 *= factor;
}
