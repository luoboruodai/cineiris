#pragma once
// KinoLens for After Effects — Shared Core Types (Master-owned contract)
// Pure C++17, zero AE SDK dependency so all optical modules can be unit-tested offline.

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

namespace aliris {

constexpr float kPi = 3.14159265358979323846f;
constexpr float kTwoPi = 6.28318530717958647692f;
constexpr float kDegToRad = kPi / 180.0f;

struct Vec2 {
    float x = 0.0f;
    float y = 0.0f;
};

struct Color3 {
    float r = 1.0f;
    float g = 1.0f;
    float b = 1.0f;
};

struct PixelF {
    float r = 0.0f;
    float g = 0.0f;
    float b = 0.0f;
    float a = 1.0f;
};

// Straight-alpha float RGBA image (core internal canonical format).
// AE bridge converts premultiplied 8/16/32f AE worlds <-> FloatImage.
struct FloatImage {
    int width = 0;
    int height = 0;
    std::vector<PixelF> pixels;

    FloatImage() = default;
    FloatImage(int w, int h, PixelF fill = {0.0f, 0.0f, 0.0f, 0.0f})
        : width(std::max(0, w)),
          height(std::max(0, h)),
          pixels(static_cast<size_t>(std::max(0, w)) * static_cast<size_t>(std::max(0, h)), fill) {}

    bool empty() const { return width <= 0 || height <= 0 || pixels.empty(); }
    bool inBounds(int x, int y) const { return x >= 0 && x < width && y >= 0 && y < height; }

    PixelF& at(int x, int y) { return pixels[static_cast<size_t>(y) * width + x]; }
    const PixelF& at(int x, int y) const { return pixels[static_cast<size_t>(y) * width + x]; }

    // Clamped bilinear sample at continuous pixel coordinates (0..w-1, 0..h-1).
    PixelF sampleBilinear(float x, float y) const {
        if (empty()) return {0.0f, 0.0f, 0.0f, 0.0f};
        if (!std::isfinite(x)) x = 0.0f;
        if (!std::isfinite(y)) y = 0.0f;
        x = std::clamp(x, 0.0f, static_cast<float>(width - 1));
        y = std::clamp(y, 0.0f, static_cast<float>(height - 1));
        const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, width - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, height - 1);
        const int x1 = std::min(x0 + 1, width - 1);
        const int y1 = std::min(y0 + 1, height - 1);
        const float fx = x - static_cast<float>(x0);
        const float fy = y - static_cast<float>(y0);
        const PixelF& p00 = at(x0, y0);
        const PixelF& p10 = at(x1, y0);
        const PixelF& p01 = at(x0, y1);
        const PixelF& p11 = at(x1, y1);
        auto lerp = [](float a, float b, float t) { return a + (b - a) * t; };
        PixelF top{lerp(p00.r, p10.r, fx), lerp(p00.g, p10.g, fx), lerp(p00.b, p10.b, fx), lerp(p00.a, p10.a, fx)};
        PixelF bot{lerp(p01.r, p11.r, fx), lerp(p01.g, p11.g, fx), lerp(p01.b, p11.b, fx), lerp(p01.a, p11.a, fx)};
        return {lerp(top.r, bot.r, fy), lerp(top.g, bot.g, fy), lerp(top.b, bot.b, fy), lerp(top.a, bot.a, fy)};
    }
};

// Single-channel float buffer (used for depth, CoC, aperture masks, etc.).
struct ScalarField {
    int width = 0;
    int height = 0;
    std::vector<float> data;

    ScalarField() = default;
    ScalarField(int w, int h, float fill = 0.0f)
        : width(std::max(0, w)),
          height(std::max(0, h)),
          data(static_cast<size_t>(std::max(0, w)) * static_cast<size_t>(std::max(0, h)), fill) {}

    bool empty() const { return width <= 0 || height <= 0 || data.empty(); }
    bool inBounds(int x, int y) const { return x >= 0 && x < width && y >= 0 && y < height; }
    float& at(int x, int y) { return data[static_cast<size_t>(y) * width + x]; }
    float at(int x, int y) const { return data[static_cast<size_t>(y) * width + x]; }

    float sampleBilinear(float x, float y) const {
        if (empty()) return 0.0f;
        if (!std::isfinite(x)) x = 0.0f;
        if (!std::isfinite(y)) y = 0.0f;
        x = std::clamp(x, 0.0f, static_cast<float>(width - 1));
        y = std::clamp(y, 0.0f, static_cast<float>(height - 1));
        const int x0 = std::clamp(static_cast<int>(std::floor(x)), 0, width - 1);
        const int y0 = std::clamp(static_cast<int>(std::floor(y)), 0, height - 1);
        const int x1 = std::min(x0 + 1, width - 1);
        const int y1 = std::min(y0 + 1, height - 1);
        const float fx = x - static_cast<float>(x0);
        const float fy = y - static_cast<float>(y0);
        const float top = at(x0, y0) + (at(x1, y0) - at(x0, y0)) * fx;
        const float bot = at(x0, y1) + (at(x1, y1) - at(x0, y1)) * fx;
        return top + (bot - top) * fy;
    }
};

// --- Enums (values match 1-based AE popup indices where applicable) ---

enum class UILanguage : int {
    Bilingual = 1,  // 中文 / English
    Chinese = 2,    // 中文
    English = 3     // English
};

enum class LensPreset : int {
    DoubleGauss50 = 1,
    Petzval85 = 2,
    Anamorphic40 = 3,
    VintagePrime35 = 4,
    Custom = 5,
    CinemaScope = 6
};

enum class PupilProfile : int {
    Native = 1,
    Soft = 2,
    Ring = 3
};

enum class BarsAspect : int {
    Off = 1,
    Flat185 = 2,
    Univisium200 = 3,
    Scope239 = 4,
    Ultra276 = 5,
    Custom = 6
};

enum class DepthSource : int {
    AutoLumaGradient = 1,  // Built-in luminance + vertical/radial gradient (works on any layer/adjustment layer)
    ExternalLayer = 2,     // User-selected Depth Layer
    AlphaChannel = 3,      // Input alpha as depth
    RadialDistance = 4,    // Distance from optical center
    FlatPlane = 5          // Uniform mid/far plane (for pure lens aberration / breathing)
};

enum class DepthMode : int {
    PositiveZ = 1,   // Near=dark(0), Far=bright(1)
    NegativeZ = 2,   // Near=bright(1), Far=dark(0)
    Normalized = 3,  // Direct 0..1 normalized
    LinearMeters = 4 // Linear distance in meters
};

enum class ApertureShape : int {
    Round = 1,
    Polygon = 2,
    Heart = 3,
    Star = 4,
    Flower = 5,
    CatEye = 6,
    CustomMap = 7
};

enum class QualityLevel : int {
    Draft = 1,     // 32 samples
    Preview = 2,   // 96 samples
    Standard = 3,  // 256 samples
    Final = 4      // 768 samples
};

enum class DisplayMode : int {
    Beauty = 1,
    DepthMap = 2,
    CoC = 3,
    Aperture = 4
};

// Complete parameter snapshot passed from AE bridge to the pure C++17 core.
struct IrisParams {
    UILanguage uiLanguage = UILanguage::Bilingual;
    LensPreset lensPreset = LensPreset::DoubleGauss50;

    // 1. Lens & Focus
    DepthSource depthSource = DepthSource::AutoLumaGradient;
    DepthMode depthMode = DepthMode::PositiveZ;
    float focusDistanceM = 2.5f;    // Meters (used for breathing & LinearMeters mode)
    float rackFocus = 0.35f;        // 0..1 normalized focus plane for normalized depth modes
    float blurRadiusPx = 28.0f;     // Max Circle of Confusion radius in pixels
    float focusBand = 0.035f;       // Dead-zone around focal plane that stays sharp
    float depthGain = 1.0f;
    float depthBias = 0.0f;
    float fieldCurvature = 0.0f;    // -1..1 Petzval field curvature
    bool spreadForeground = true;
    bool protectEdges = true;

    // 2. Aperture & Iris
    ApertureShape apertureShape = ApertureShape::Round;
    int blades = 6;                 // 3..16 (used when apertureShape == Polygon)
    float roundness = 0.0f;         // 0..1 polygon -> curved blades -> circle
    float bladeOpening = 0.85f;     // 0.1..1.0
    float rotationDeg = 0.0f;
    float bladeSoftness = 0.02f;    // 0..0.3
    float rotationOnCloseDeg = 0.0f;// -90..90 blade twist as opening closes
    float mapScale = 1.0f;          // 0.1..3.0
    float mapAngleDeg = 0.0f;       // -180..180 (foreground flips 180 deg relative to background)
    float anamorphicRatio = 1.0f;   // 0.5..2.5 (vertical/horizontal bokeh squeeze)

    // 3. Swirl & Aberrations
    float swirl = 0.0f;             // -2..2 tangential Petzval stretch
    float coma = 0.0f;              // -50..50 off-axis comet tail
    float astigmatism = 0.0f;       // -50..50 sagittal vs tangential focus split
    float catEyeVignette = 0.0f;    // 0..1 mechanical vignetting toward frame corners
    float bokehCA = 0.0f;           // -2..2 longitudinal chromatic aberration (fringing)
    float lateralCA = 0.0f;         // 0..20 transverse RGB scaling toward edges
    float lensDistortion = 0.0f;    // -0.5..0.5 barrel/pincushion
    float opticCenterX = 0.5f;      // 0..1 normalized
    float opticCenterY = 0.5f;      // 0..1 normalized

    // 4. Focus Breathing
    bool breathingEnabled = false;
    float breathingAmount = 0.35f;  // -1..1 FOV scale strength
    float breathingX = 1.0f;        // -1..1 horizontal multiplier/offset
    float breathingY = 1.0f;        // -1..1 vertical multiplier/offset
    float focusNearM = 0.85f;       // Near reference distance (max breathing)
    float focusFarM = 8.0f;         // Far reference distance (zero breathing)

    // 5. Bokeh & Finish
    float highlightGain = 1.5f;     // 0..8 specular bokeh boost
    float rimIntensity = 0.4f;      // 0..3 soap-bubble rim brightness
    float rimWidth = 0.115f;        // 0.01..0.4
    float impression = 0.0f;        // -1..1 front/back bokeh distribution inversion
    float onionRings = 0.0f;        // 0..1 aspherical onion-ring texture
    int ringCount = 11;             // 2..32
    float deakinizer = 0.0f;        // 0..1 peripheral bokeh smear
    float arcsIntensity = 0.0f;     // 0..1 internal reflection arcs
    Color3 arcsColor{0.65f, 0.88f, 1.0f};
    float ringGlow = 0.0f;          // 0..1 creative rainbow/chromatic ring glow
    float bloomAmount = 0.15f;      // 0..1 highlight diffusion
    float bloomThreshold = 0.8f;    // 0..4
    float bloomWarmth = 0.0f;       // -1..1 cool..warm tint

    // 6. Quality & Display
    QualityLevel quality = QualityLevel::Preview;
    DisplayMode displayMode = DisplayMode::Beauty;
    float mixPercent = 100.0f;      // 0..100

    // 7. Cinema Optics
    PupilProfile pupilProfile = PupilProfile::Native;
    float streakAmount = 0.0f;      // 0..2
    float streakLength = 0.15f;     // 0.01..0.50, fraction of frame width
    float ghostAmount = 0.0f;       // 0..1
    float veilAmount = 0.0f;        // 0..1
    float flareThreshold = 0.8f;    // 0..8, scene luminance
    Color3 coatingTint{128.0f / 255.0f, 191.0f / 255.0f, 1.0f};
    float vignetteStops = 0.0f;     // 0..4 EV at farthest corner

    // 8. Film & Framing
    float halationAmount = 0.0f;    // 0..1
    float halationRadiusPx = 6.0f;  // 1..64 full-res px, scaled once by the host
    float grainAmount = 0.0f;       // 0..0.2, midtone RMS
    float grainSizePx = 1.5f;      // 1..8 full-res px, scaled once by the host
    float grainChroma = 0.15f;     // 0..1, independent channel fraction
    int grainSeed = 1;             // 0..65535, keyframe for changing grain
    float rolloff = 0.0f;          // 0..1
    float blackPoint = 0.0f;       // -0.1..0.1
    BarsAspect barsAspect = BarsAspect::Off;
    float customAspect = 2.39f;    // 1..4, display width / height
};

// Frame-local, normalized after pupil weighting. The chief ray is entry zero.
struct PupilTap {
    Vec2 uv{};
    float weight = 0.0f;
    float radius = 0.0f;  // min(1, hypot(uv.x, uv.y)) for aberrations
};

// Frame-level render context (thread-safe, immutable during render).
struct RenderContext {
    int width = 0;
    int height = 0;
    float pixelAspect = 1.0f;
    int qualitySamples = 96;        // Resolved sample count from QualityLevel
    uint32_t randomSeed = 0xA11715u;
    float downsampleAspect = 1.0f;  // downsample_y / downsample_x for v2 display geometry
};

// Optional external inputs provided by AE bridge (may be empty if not connected).
struct ExternalInputs {
    const FloatImage* depthLayer = nullptr;     // External depth layer (if DepthSource::ExternalLayer)
    const FloatImage* apertureLayer = nullptr;  // External aperture map layer (if ApertureShape::CustomMap)
};

}  // namespace aliris
