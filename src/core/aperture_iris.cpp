// CineIris for After Effects — Seat 2: Aperture & Iris Module
// Pure C++17, thread-safe (no shared mutable state), zero AE SDK dependency.

#include "core/aperture_iris.h"

#include <algorithm>
#include <cmath>
#include <cstddef>
#include <vector>

namespace aliris {
namespace {

constexpr float kGoldenAngle = 2.39996323f;  // pi * (3 - sqrt(5)), golden angle in radians
constexpr float kR2Alpha1 = 0.7548776662466927f;  // 1 / plastic constant
constexpr float kR2Alpha2 = 0.5698402909980532f;  // 1 / plastic constant^2

struct SanitizedAperture {
    ApertureShape shape = ApertureShape::Round;
    int blades = 6;
    float roundness = 0.0f;
    float opening = 0.85f;
    float softness = 0.02f;
    float rotationRad = 0.0f;
    float mapScale = 1.0f;
    float mapAngleRad = 0.0f;
    float scaleX = 1.0f;  // Anamorphic horizontal semi-axis (<= 1)
    float scaleY = 1.0f;  // Anamorphic vertical semi-axis (<= 1)
    bool useCustomMap = false;
};

inline float finiteOr(float v, float fallback) {
    return std::isfinite(v) ? v : fallback;
}

// Structural validity check beyond FloatImage::empty(): guards against malformed
// buffers whose pixel vector is shorter than width * height (prevents OOB reads).
inline bool isImageUsable(const FloatImage& img) {
    if (img.width <= 0 || img.height <= 0) return false;
    const std::size_t need =
        static_cast<std::size_t>(img.width) * static_cast<std::size_t>(img.height);
    return img.pixels.size() >= need;
}

// Wrap an angle in degrees into [-180, 180] so large rotations keep full trig precision.
inline float wrapDegreesToRad(double deg) {
    if (!std::isfinite(deg)) return 0.0f;
    const double wrapped = std::fmod(deg, 360.0);
    return static_cast<float>(wrapped * (3.14159265358979323846 / 180.0));
}

inline float smoothstep(float edge0, float edge1, float x) {
    const float denom = edge1 - edge0;
    if (std::fabs(denom) <= 1e-8f) {
        return (x < edge0) ? 0.0f : 1.0f;
    }
    const float t = std::clamp((x - edge0) / denom, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

inline float transmissionFromSDF(float d, float softness) {
    if (softness <= 1e-5f) {
        return (d <= 0.0f) ? 1.0f : 0.0f;
    }
    return smoothstep(softness, -softness, d);
}

SanitizedAperture sanitizeParams(const IrisParams& params, const FloatImage* customMap) {
    SanitizedAperture s;
    s.shape = params.apertureShape;
    s.blades = std::clamp(params.blades, 3, 16);
    // std::clamp propagates NaN, so every float parameter is made finite first.
    s.roundness = std::clamp(finiteOr(params.roundness, 0.0f), 0.0f, 1.0f);
    s.opening = std::clamp(finiteOr(params.bladeOpening, 0.85f), 0.05f, 1.0f);
    s.softness = std::min(std::clamp(finiteOr(params.bladeSoftness, 0.02f), 0.0f, 0.5f), s.opening);

    const double rotDeg = static_cast<double>(finiteOr(params.rotationDeg, 0.0f));
    const double closeTwistDeg = static_cast<double>(finiteOr(params.rotationOnCloseDeg, 0.0f));
    const double totalRotDeg = rotDeg + closeTwistDeg * (1.0 - static_cast<double>(s.opening));
    s.rotationRad = wrapDegreesToRad(totalRotDeg);
    s.mapScale = std::clamp(finiteOr(params.mapScale, 1.0f), 0.05f, 10.0f);
    s.mapAngleRad = wrapDegreesToRad(static_cast<double>(finiteOr(params.mapAngleDeg, 0.0f)));

    const float anamorphic = std::clamp(finiteOr(params.anamorphicRatio, 1.0f), 0.1f, 10.0f);
    if (anamorphic > 1.0f) {
        // Anamorphic squeeze: >1 yields vertically elongated oval bokeh inside [-1, 1]^2.
        s.scaleX = 1.0f / anamorphic;
        s.scaleY = 1.0f;
    } else if (anamorphic < 1.0f) {
        s.scaleX = 1.0f;
        s.scaleY = anamorphic;
    }

    s.useCustomMap = (s.shape == ApertureShape::CustomMap) && (customMap != nullptr) &&
                     isImageUsable(*customMap);
    return s;
}

// Exact signed distance to a regular N-gon of circumradius r (Inigo Quilez),
// oriented with a vertex straight up (+y) and N-fold symmetry about the origin.
float sdRegularPolygon(float px, float py, float r, int n) {
    const float an = kPi / static_cast<float>(n);
    const float twoAn = 2.0f * an;
    const float cosAn = std::cos(an);
    const float sinAn = std::sin(an);

    // Angle measured from +y so a vertex sits at (0, r); fold into [-an, an].
    const float phi = std::atan2(px, py);
    float bn = std::fmod(phi, twoAn);
    if (bn < 0.0f) bn += twoAn;
    bn -= an;

    const float len = std::hypot(px, py);
    float qx = len * std::cos(bn) - r * cosAn;
    float qy = len * std::fabs(std::sin(bn)) - r * sinAn;
    qy += std::clamp(-qy, 0.0f, r * sinAn);

    const float d = std::hypot(qx, qy);
    return (qx >= 0.0f) ? d : -d;
}

// Exact analytic 2D heart SDF (Inigo Quilez), recentered and scaled into [-1, 1]^2
// with lobes up (+y), cleft near y = +0.625, and tip near y = -0.764.
float sdHeart(float px, float py) {
    constexpr float kScale = 0.72f;
    constexpr float kOffsetY = 0.55f;
    const float x = std::fabs(px) * kScale;
    const float y = py * kScale + kOffsetY;

    auto dot2 = [](float ax, float ay) { return ax * ax + ay * ay; };
    if (y + x > 1.0f) {
        return std::sqrt(dot2(x - 0.25f, y - 0.75f)) - std::sqrt(2.0f) * 0.25f;
    }
    const float d1 = dot2(x, y - 1.0f);
    const float m = 0.5f * std::max(x + y, 0.0f);
    const float d2 = dot2(x - m, y - m);
    const float dist = std::sqrt(std::min(d1, d2));
    return (x - y >= 0.0f) ? dist : -dist;
}

// Exact 5-pointed star SDF (Inigo Quilez) with outer vertex at +y.
// r = outer radius, rf = inner/outer radius ratio.
float sdStar5(float px, float py, float r, float rf) {
    constexpr float k1x = 0.809016994375f;
    constexpr float k1y = -0.587785252292f;
    constexpr float k2x = -k1x;
    constexpr float k2y = k1y;

    float x = std::fabs(px);
    float y = py;

    const float d1 = k1x * x + k1y * y;
    if (d1 > 0.0f) {
        x -= 2.0f * d1 * k1x;
        y -= 2.0f * d1 * k1y;
    }
    const float d2 = k2x * x + k2y * y;
    if (d2 > 0.0f) {
        x -= 2.0f * d2 * k2x;
        y -= 2.0f * d2 * k2y;
    }
    x = std::fabs(x);
    y -= r;

    const float bax = rf * (-k1y);
    const float bay = rf * k1x - 1.0f;
    const float baDot = bax * bax + bay * bay;
    const float h = std::clamp((x * bax + y * bay) / baDot, 0.0f, r);
    const float ex = x - bax * h;
    const float ey = y - bay * h;
    const float dist = std::hypot(ex, ey);
    return (y * bax - x * bay >= 0.0f) ? dist : -dist;
}

// First-order Euclidean SDF for polar 5-petal flower r(theta) = 0.62 + 0.32 * cos(5 * theta).
float sdFlower(float px, float py) {
    const float r = std::hypot(px, py);
    const float theta = std::atan2(py, px);
    const float boundary = 0.62f + 0.32f * std::cos(5.0f * theta);
    const float dBoundary = -1.6f * std::sin(5.0f * theta);
    const float denom = std::max(r, boundary);
    const float slope = dBoundary / denom;
    const float grad = std::sqrt(1.0f + slope * slope);
    return (r - boundary) / grad;
}

// Mechanical-vignetting cat-eye: intersection of two equal circles offset along X.
// Centrally symmetric (180-deg invariant), vertical pointed-oval inside [-1, 1]^2.
float sdCatEye(float px, float py) {
    constexpr float kRadius = 1.05f;
    constexpr float kOffset = 0.48f;
    const float d1 = std::hypot(px + kOffset, py) - kRadius;
    const float d2 = std::hypot(px - kOffset, py) - kRadius;
    return std::max(d1, d2);
}

// Signed distance in local (unrotated, un-squeezed) shape space.
// For CustomMap (or fallback when no map is bound), returns the Round disk SDF.
float evalLocalSDF(float sx, float sy, const SanitizedAperture& s) {
    switch (s.shape) {
        case ApertureShape::Polygon: {
            const float dPoly = sdRegularPolygon(sx, sy, s.opening, s.blades);
            if (s.roundness <= 0.0f) return dPoly;
            const float dCirc = std::hypot(sx, sy) - s.opening;
            if (s.roundness >= 1.0f) return dCirc;
            return dPoly + (dCirc - dPoly) * s.roundness;
        }
        case ApertureShape::Heart:
            return sdHeart(sx / s.opening, sy / s.opening) * s.opening;
        case ApertureShape::Star:
            return sdStar5(sx / s.opening, sy / s.opening, 0.92f, 0.45f) * s.opening;
        case ApertureShape::Flower:
            return sdFlower(sx / s.opening, sy / s.opening) * s.opening;
        case ApertureShape::CatEye:
            return sdCatEye(sx / s.opening, sy / s.opening) * s.opening;
        case ApertureShape::Round:
        case ApertureShape::CustomMap:
        default:
            return std::hypot(sx, sy) - s.opening;
    }
}

// Sample external aperture map luminance * alpha in local shape space.
// Non-square maps use aspect-preserving normalization on the shorter side so the
// centered inscribed square maps to [-1, 1]^2: a circle drawn in a 16:9 layer stays
// circular and the same size as in a 1:1 layer (long-axis overflow is cropped).
// Square maps keep the exact [-1, 1]^2 mapping.
float evalCustomMapLocal(float sx, float sy, const SanitizedAperture& s, const FloatImage* customMap) {
    if (customMap == nullptr || !isImageUsable(*customMap)) return 0.0f;
    const float c = std::cos(s.mapAngleRad);
    const float sn = std::sin(s.mapAngleRad);
    const float mx = c * sx + sn * sy;
    const float my = -sn * sx + c * sy;

    const float mw = static_cast<float>(customMap->width);
    const float mh = static_cast<float>(customMap->height);
    const float fitX = (mw > mh) ? (mw / mh) : 1.0f;
    const float fitY = (mh > mw) ? (mh / mw) : 1.0f;

    const float effScale = std::max(1e-4f, s.mapScale * s.opening);
    const float extentX = effScale * fitX;
    const float extentY = effScale * fitY;
    if (!std::isfinite(mx) || !std::isfinite(my) ||
        mx < -extentX || mx > extentX || my < -extentY || my > extentY) {
        return 0.0f;
    }

    const float nx = mx / extentX;
    const float ny = my / extentY;
    const float px = (nx * 0.5f + 0.5f) * (mw - 1.0f);
    const float py = (0.5f - ny * 0.5f) * (mh - 1.0f);
    const PixelF p = customMap->sampleBilinear(px, py);
    const float r = std::max(0.0f, finiteOr(p.r, 0.0f));
    const float g = std::max(0.0f, finiteOr(p.g, 0.0f));
    const float b = std::max(0.0f, finiteOr(p.b, 0.0f));
    const float a = std::clamp(finiteOr(p.a, 0.0f), 0.0f, 1.0f);
    const double luma = 0.2126 * static_cast<double>(r) +
                        0.7152 * static_cast<double>(g) +
                        0.0722 * static_cast<double>(b);
    const double trans = luma * static_cast<double>(a);
    return std::isfinite(trans) ? static_cast<float>(std::clamp(trans, 0.0, 1.0)) : 0.0f;
}

float evalLocalTransmission(float sx, float sy, const SanitizedAperture& s, const FloatImage* customMap) {
    if (s.useCustomMap) {
        return evalCustomMapLocal(sx, sy, s, customMap);
    }
    const float d = evalLocalSDF(sx, sy, s);
    return std::isfinite(d) ? transmissionFromSDF(d, s.softness) : 0.0f;
}

// Convert pupil-plane (u, v) into local shape coordinates:
// undo anamorphic squeeze -> foreground 180-deg inversion -> undo iris rotation.
inline void pupilToLocalTrig(float u, float v, const SanitizedAperture& s,
                             float cosRot, float sinRot, bool isForeground,
                             float& outSx, float& outSy) {
    float ax = u / s.scaleX;
    float ay = v / s.scaleY;
    if (isForeground) {
        ax = -ax;
        ay = -ay;
    }
    outSx = cosRot * ax + sinRot * ay;
    outSy = -sinRot * ax + cosRot * ay;
}

float evalTransmissionSanitized(float u, float v, const SanitizedAperture& s,
                                float cosRot, float sinRot,
                                const FloatImage* customMap, bool isForeground) {
    if (!std::isfinite(u) || !std::isfinite(v)) {
        return 0.0f;
    }
    float sx = 0.0f;
    float sy = 0.0f;
    pupilToLocalTrig(u, v, s, cosRot, sinRot, isForeground, sx, sy);
    const float t = evalLocalTransmission(sx, sy, s, customMap);
    return std::isfinite(t) ? std::clamp(t, 0.0f, 1.0f) : 0.0f;
}

// Convert local shape coordinates back to pupil-plane (u, v).
inline void localToPupilTrig(float sx, float sy, const SanitizedAperture& s,
                             float cosRot, float sinRot, bool isForeground,
                             float& outU, float& outV) {
    float ax = cosRot * sx - sinRot * sy;
    float ay = sinRot * sx + cosRot * sy;
    if (isForeground) {
        ax = -ax;
        ay = -ay;
    }
    outU = ax * s.scaleX;
    outV = ay * s.scaleY;
}

// Bisection for the exact radial distance along (dx, dy) where local SDF == targetD.
// All procedural shapes are star-shaped about the origin with monotone outward SDF sign.
float findRadialCrossing(float dx, float dy, const SanitizedAperture& s,
                         float targetD, float lo, float hi) {
    for (int expand = 0; expand < 5; ++expand) {
        if (evalLocalSDF(dx * hi, dy * hi, s) >= targetD) break;
        hi = hi * 1.5f + 0.1f;
    }
    for (int iter = 0; iter < 28; ++iter) {
        const float mid = 0.5f * (lo + hi);
        if (evalLocalSDF(dx * mid, dy * mid, s) < targetD) {
            lo = mid;
        } else {
            hi = mid;
        }
    }
    return 0.5f * (lo + hi);
}

void normalizeWeights(std::vector<float>& weights) {
    double sum = 0.0;
    for (float w : weights) {
        if (std::isfinite(w) && w > 0.0f) sum += static_cast<double>(w);
    }
    if (!std::isfinite(sum) || sum <= 0.0 || weights.empty()) {
        const float uniform = weights.empty() ? 0.0f : 1.0f / static_cast<float>(weights.size());
        for (float& w : weights) w = uniform;
        return;
    }
    // Divide in double per weight so a tiny `sum` cannot overflow an `inv` factor.
    for (float& w : weights) {
        w = (std::isfinite(w) && w > 0.0f) ? static_cast<float>(static_cast<double>(w) / sum) : 0.0f;
    }
}

// Keep every offset strictly inside [-1, 1]^2 with a single uniform rescale
// (only triggers when wide-open + large softness extends past the unit pupil).
void clampOffsetsToUnitPupil(std::vector<Vec2>& offsets) {
    float maxExtent = 0.0f;
    for (const Vec2& o : offsets) {
        maxExtent = std::max(maxExtent, std::max(std::fabs(o.x), std::fabs(o.y)));
    }
    if (maxExtent > 1.0f) {
        const float inv = 1.0f / maxExtent;
        for (Vec2& o : offsets) {
            o.x *= inv;
            o.y *= inv;
        }
    }
}

}  // namespace

float evaluateApertureTransmission(float u, float v,
                                   const IrisParams& params,
                                   const FloatImage* customMap,
                                   bool isForeground) {
    const SanitizedAperture s = sanitizeParams(params, customMap);
    return evalTransmissionSanitized(u, v, s, std::cos(s.rotationRad), std::sin(s.rotationRad),
                                     customMap, isForeground);
}

ApertureSampleSet generateApertureSamples(int sampleCount,
                                          const IrisParams& params,
                                          const FloatImage* customMap,
                                          bool isForeground) {
    ApertureSampleSet out;
    if (sampleCount <= 0) {
        return out;
    }

    const SanitizedAperture s = sanitizeParams(params, customMap);
    const float cosRot = std::cos(s.rotationRad);
    const float sinRot = std::sin(s.rotationRad);
    out.count = sampleCount;
    out.offsets.resize(static_cast<std::size_t>(sampleCount));
    out.weights.resize(static_cast<std::size_t>(sampleCount));

    if (s.useCustomMap) {
        // Arbitrary custom maps need not be star-shaped: use deterministic R2
        // low-discrepancy rejection over the full unit pupil [-1, 1]^2, weighted by
        // transmission. Sampling the full unit square (not just [-scaleX, scaleX] x
        // [-scaleY, scaleY]) is required because mapScale * opening > 1 with an
        // anamorphic squeeze lets valid pupil coordinates extend past the squeezed box.
        std::vector<Vec2> acceptedOffsets;
        std::vector<float> acceptedWeights;
        acceptedOffsets.reserve(static_cast<std::size_t>(sampleCount));
        acceptedWeights.reserve(static_cast<std::size_t>(sampleCount));

        // 64-bit arithmetic avoids signed-int overflow in `sampleCount * 256` (UB).
        const long long maxCandidates =
            std::min(std::max(static_cast<long long>(sampleCount) * 256LL, 65536LL), 8000000LL);
        for (long long i = 1;
             i <= maxCandidates && static_cast<int>(acceptedOffsets.size()) < sampleCount;
             ++i) {
            // Double-precision R2 sequence keeps the fractional part accurate for large i.
            const double di = static_cast<double>(i);
            const float fx = static_cast<float>(0.5 + std::fmod(static_cast<double>(kR2Alpha1) * di, 1.0));
            const float fy = static_cast<float>(0.5 + std::fmod(static_cast<double>(kR2Alpha2) * di, 1.0));
            const float u = (fx >= 1.0f ? (fx - 1.0f) : fx) * 2.0f - 1.0f;
            const float v = (fy >= 1.0f ? (fy - 1.0f) : fy) * 2.0f - 1.0f;
            const float t = evalTransmissionSanitized(u, v, s, cosRot, sinRot, customMap, isForeground);
            if (t > 1e-4f) {
                acceptedOffsets.push_back({u, v});
                acceptedWeights.push_back(t);
            }
        }

        if (!acceptedOffsets.empty()) {
            const std::size_t k = acceptedOffsets.size();
            for (int i = 0; i < sampleCount; ++i) {
                const std::size_t idx = static_cast<std::size_t>(i) % k;
                out.offsets[static_cast<std::size_t>(i)] = acceptedOffsets[idx];
                out.weights[static_cast<std::size_t>(i)] = acceptedWeights[idx];
            }
            normalizeWeights(out.weights);
            clampOffsetsToUnitPupil(out.offsets);
            return out;
        }
        // Completely opaque map: fall through to Round procedural sampling so weights stay valid.
    }

    // Procedural star-shaped apertures: Vogel / golden-angle disk radially projected onto the
    // exact SDF boundary, with Jacobian weight R(theta)^2 so irradiance stays uniform and
    // straight polygon blade edges remain crisp (no rejection noise).
    SanitizedAperture proc = s;
    if (proc.shape == ApertureShape::CustomMap) {
        proc.shape = ApertureShape::Round;
        proc.useCustomMap = false;
    }

    const bool isRound = (proc.shape == ApertureShape::Round);
    const double invN = 1.0 / static_cast<double>(sampleCount);
    constexpr double kTwoPi = 6.28318530717958647692;
    for (int i = 0; i < sampleCount; ++i) {
        const float rNorm = std::sqrt(static_cast<float>((static_cast<double>(i) + 0.5) * invN));
        // Double-precision wrapped angle keeps cos/sin accurate even for large sampleCount.
        const float theta = static_cast<float>(
            std::fmod(static_cast<double>(i) * static_cast<double>(kGoldenAngle), kTwoPi));
        const float dx = std::cos(theta);
        const float dy = std::sin(theta);

        float rOuter = proc.opening + proc.softness;
        if (!isRound) {
            const float rZero = findRadialCrossing(dx, dy, proc, 0.0f, 0.0f, 1.5f);
            rOuter = rZero;
            if (proc.softness > 1e-5f) {
                rOuter = findRadialCrossing(dx, dy, proc, proc.softness,
                                            rZero, rZero + 2.0f * proc.softness + 0.02f);
            }
        }

        const float r = rNorm * rOuter;
        const float sx = r * dx;
        const float sy = r * dy;
        const float trans = evalLocalTransmission(sx, sy, proc, nullptr);

        float u = 0.0f;
        float v = 0.0f;
        localToPupilTrig(sx, sy, proc, cosRot, sinRot, isForeground, u, v);

        out.offsets[static_cast<std::size_t>(i)] = {u, v};
        // Radial warp Jacobian: area element scales by rOuter^2; rNorm is already
        // equalized by the Vogel spiral's uniform unit-disk area distribution.
        out.weights[static_cast<std::size_t>(i)] = rOuter * rOuter * trans;
    }

    normalizeWeights(out.weights);
    clampOffsetsToUnitPupil(out.offsets);
    return out;
}

FloatImage renderAperturePreview(int width, int height,
                                 const IrisParams& params,
                                 const FloatImage* customMap) {
    if (width <= 0 || height <= 0) {
        return FloatImage();
    }

    const PixelF bg{0.030f, 0.035f, 0.045f, 1.0f};
    const PixelF fg{0.960f, 0.970f, 1.000f, 1.0f};
    FloatImage out(width, height, bg);

    const SanitizedAperture s = sanitizeParams(params, customMap);
    const float cosRot = std::cos(s.rotationRad);
    const float sinRot = std::sin(s.rotationRad);

    const float aspect = static_cast<float>(width) / static_cast<float>(height);
    constexpr float kFit = 1.0f / 0.82f;  // Leave an 18% dark margin around the unit pupil
    const float sxScale = (aspect >= 1.0f ? aspect : 1.0f) * kFit;
    const float syScale = (aspect >= 1.0f ? 1.0f : 1.0f / aspect) * kFit;

    // 2x2 rotated-grid supersampling for crisp anti-aliased blade edges.
    constexpr float kSubX[4] = {0.125f, 0.375f, 0.625f, 0.875f};
    constexpr float kSubY[4] = {0.375f, 0.875f, 0.125f, 0.625f};

    const float invW = 1.0f / static_cast<float>(width);
    const float invH = 1.0f / static_cast<float>(height);

    for (int y = 0; y < height; ++y) {
        for (int x = 0; x < width; ++x) {
            float transSum = 0.0f;
            for (int k = 0; k < 4; ++k) {
                const float ndcX = ((static_cast<float>(x) + kSubX[k]) * invW) * 2.0f - 1.0f;
                const float ndcY = 1.0f - ((static_cast<float>(y) + kSubY[k]) * invH) * 2.0f;
                const float u = ndcX * sxScale;
                const float v = ndcY * syScale;
                transSum += evalTransmissionSanitized(u, v, s, cosRot, sinRot, customMap, false);
            }
            const float t = transSum * 0.25f;
            PixelF& dst = out.at(x, y);
            dst.r = bg.r + (fg.r - bg.r) * t;
            dst.g = bg.g + (fg.g - bg.g) * t;
            dst.b = bg.b + (fg.b - bg.b) * t;
            dst.a = 1.0f;
        }
    }
    return out;
}

}  // namespace aliris
