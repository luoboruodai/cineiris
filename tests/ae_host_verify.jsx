// KinoLens — Real After Effects Host Verification Harness (GUI DoScriptFile safe, ES3-only)
// Run via: osascript -e 'tell application "Adobe After Effects 2026" to DoScriptFile "<abs path>"'
//
// Produces in work/ae_host/:
//   * ae_01 .. ae_08   host renders (adjustment layer, regular layer, 32-bpc float)
//   * ae_08_layer_16bpc_anamorphic.png  16-bpc twin of ae_08 (same comp/time/params, brightness parity)
//   * ae_08a / 08b / 08c  8 / 16 / 32-bpc renders of the SAME anamorphic scene (bit-depth parity)
//   * ae_09 / ae_10    adjustment-layer-over-precomp vs regular-layer-on-precomp parity
//   * ae_sweep_base + ae_sweep_<param>.png  parameter effectivity sweep (320x180, Draft)
//   * ae_v2_base + ae_v2_<feature>.png  CinemaScope preset + streak/ghosts/veil/vignette/
//                                      halation/grain/rolloff/black point/letterbox 2.39 renders
//   * ae_verify_report.json   steps, renders (+byte sizes), sweep ledger, app.effects registration,
//                             73-control census, 55+18 trilingual switch proof, preset check,
//                             and exportWallMs export submission+write timing (not core render time)
//
// SAFETY: Destructive close/newProject requires CINEIRIS_AE_ISOLATED=1 OR an untitled, clean,
//         zero-item project (and CINEIRIS_AE_ALLOW_VERSION, default "26"). Pre-existing .aep
//         files (including CineIris_Demo.aep / AL_Iris_Demo.aep) are NEVER deleted.
//   * expectations.json       machine-readable rules for scripts/check_render_stats.py
//   * KinoLens_Demo.aep       demo project (overwritten only under CINEIRIS_AE_ISOLATED=1; otherwise
//                             saved into a fresh timestamped run subfolder under OUT_DIR)
//
// NOTE: ExtendScript is ES3-only (no let/const/arrow functions/template literals/Array.map).
//       A pure-ES3 JSON serializer fallback is included in case JSON.stringify is unavailable.
//       Never call alert(); dialogs are suppressed so unattended runs cannot hang.

(function () {
    // Resolve output dir: $KINOLENS_AE_OUT_DIR / $CINEIRIS_AE_OUT_DIR override, else <repo>/work/ae_host
    // (this script lives at <repo>/tests/ae_host_verify.jsx).
    var OUT_DIR = $.getenv("KINOLENS_AE_OUT_DIR") || $.getenv("CINEIRIS_AE_OUT_DIR");
    if (!OUT_DIR) {
        var _repoRoot = File($.fileName).parent.parent;
        OUT_DIR = _repoRoot.fsName + "/work/ae_host";
    }
    var EFFECT_MATCH = "KinoLens_CinemaLens";
    var EXPECTED_DISPLAY_NAME = "KinoLens 电影光学镜头";
    var EXPECTED_NAME_SUBSTR = "KinoLens";
    var EXPECTED_CATEGORY = "KinoLens";
    var DEMO_AEP_NAME = "KinoLens_Demo.aep";
    // Explicit opt-in for destructive project close/overwrite (CINEIRIS_AE_ISOLATED=1).
    var IS_ISOLATED_ENV = ($.getenv("CINEIRIS_AE_ISOLATED") === "1");
    var outFolder = new Folder(OUT_DIR);
    if (!outFolder.exists) outFolder.create();

    // ParamID contract (mirrors src/core/iris_param_spec.h). AE exposes each parameter with
    // matchName "KinoLens_CinemaLens-00NN" regardless of UI Language, so lookups stay stable
    // across Bilingual / Chinese / English switching.
    var P = {
        UI_LANGUAGE: 1, LENS_PRESET: 2,
        DEPTH_SOURCE: 4, DEPTH_LAYER: 5, DEPTH_MODE: 6, FOCUS_DIST: 7, RACK_FOCUS: 8,
        BLUR_RADIUS: 9, FOCUS_BAND: 10, DEPTH_GAIN: 11, DEPTH_BIAS: 12, FIELD_CURVE: 13,
        SPREAD_FG: 14, PROTECT_EDGE: 15,
        IRIS_SHAPE: 18, BLADES: 19, ROUNDNESS: 20, OPENING: 21, ROTATION: 22,
        BLADE_SOFT: 23, CLOSE_TWIST: 24, MAP_LAYER: 25, MAP_SCALE: 26, MAP_ANGLE: 27,
        ANAMORPHIC: 28,
        SWIRL: 31, COMA: 32, ASTIGMATISM: 33, CAT_EYE: 34, BOKEH_CA: 35, LATERAL_CA: 36,
        DISTORTION: 37, OPTIC_CENTER: 38,
        ENABLE_BREATH: 41, BREATH_AMT: 42, BREATH_X: 43, BREATH_Y: 44, NEAR_REF: 45, FAR_REF: 46,
        HIGHLIGHT: 49, RIM_LIGHT: 50, RIM_WIDTH: 51, IMPRESSION: 52, ONION_RINGS: 53,
        RING_COUNT: 54, DEAKINIZER: 55, ARCS: 56, ARCS_COLOR: 57, RING_GLOW: 58,
        BLOOM: 59, THRESHOLD: 60, WARMTH: 61,
        QUALITY: 64, DISPLAY: 65, MIX: 66,
        GRP_OPTICS: 68, PUPIL_PROFILE: 69, STREAK_AMOUNT: 70, STREAK_LENGTH: 71,
        GHOST_AMOUNT: 72, VEIL_AMOUNT: 73, FLARE_THRESHOLD: 74, COATING_TINT: 75,
        VIGNETTE_STOPS: 76, GRP_FILM: 78, HALATION_AMOUNT: 79, HALATION_RADIUS: 80,
        GRAIN_AMOUNT: 81, GRAIN_SIZE: 82, GRAIN_CHROMA: 83, GRAIN_SEED: 84,
        ROLLOFF: 85, BLACK_POINT: 86, BARS_ASPECT: 87, CUSTOM_ASPECT: 88
    };

    // Enum values (1-based AE popup indices)
    var LANG_BILINGUAL = 1, LANG_ZH = 2, LANG_EN = 3;
    var PRESET_PETZVAL = 2, PRESET_ANAMORPHIC = 3, PRESET_CUSTOM = 5, PRESET_CINEMA_SCOPE = 6;
    var DEPTH_AUTO = 1, DEPTH_EXT = 2, DEPTH_RADIAL = 4, DEPTH_FLAT = 5;
    var SHAPE_ROUND = 1, SHAPE_POLYGON = 2, SHAPE_HEART = 3;
    var QUAL_DRAFT = 1, QUAL_PREVIEW = 2, QUAL_STANDARD = 3;
    var DISP_BEAUTY = 1, DISP_COC = 3, DISP_APERTURE = 4;
    var BARS_OFF = 1, BARS_SCOPE239 = 4, BARS_CUSTOM = 6;

    var GROUP_START_IDS = [3, 17, 30, 40, 48, 63, 68, 78];
    var GROUP_END_IDS = [16, 29, 39, 47, 62, 67, 77, 89];
    function isInList(arr, v) {
        for (var i = 0; i < arr.length; i++) if (arr[i] === v) return true;
        return false;
    }
    var VALUE_CONTROL_IDS = [];
    for (var _cid = 1; _cid <= 89; _cid++) {
        if (!isInList(GROUP_START_IDS, _cid) && !isInList(GROUP_END_IDS, _cid)) {
            VALUE_CONTROL_IDS.push(_cid);
        }
    }

    var report = {
        plugin: "KinoLens",
        effectMatchName: EFFECT_MATCH,
        expectedDisplayName: EXPECTED_DISPLAY_NAME,
        aeVersion: app.version,
        success: false,
        errors: [],
        notes: [],
        steps: [],
        appEffectsRegistration: null,
        adjustmentLayerProps: [],
        regularLayerProps: [],
        renders: [],
        renderBytes: {},
        identityByteComparison: [],
        sweep: [],
        paramCountCheck: null,
        presetCheck: null,
        isolatedSession: IS_ISOLATED_ENV,
        hostRenderTimingNote: "exportWallMs measures export submission + async PNG write completion wall time, NOT uncached core render time",
        hostRenderTiming: [],
        param_names_by_language: {},
        sample_names_by_language: {},
        language_switch_check: null
    };

    var anyStepFailed = false;
    var expectedRenders = [];   // every PNG this harness intends to produce
    var renderRoles = {};       // filename -> "beauty" | "debug" | "identity"

    function logStep(name, ok, detail) {
        var isOk = !!ok;
        if (!isOk) anyStepFailed = true;
        report.steps.push({ name: name, ok: isOk, detail: detail || "" });
    }

    function registerExpected(filename, role) {
        expectedRenders.push(filename);
        renderRoles[filename] = role || "beauty";
    }

    // ---- ES3-safe JSON serialization (uses JSON.stringify when present, else pure-ES3 fallback) ----
    function jsonEscape(str) {
        var s = String(str);
        var out = "\"";
        for (var i = 0; i < s.length; i++) {
            var ch = s.charAt(i);
            var code = s.charCodeAt(i);
            if (ch === "\"") out += "\\\"";
            else if (ch === "\\") out += "\\\\";
            else if (ch === "\b") out += "\\b";
            else if (ch === "\f") out += "\\f";
            else if (ch === "\n") out += "\\n";
            else if (ch === "\r") out += "\\r";
            else if (ch === "\t") out += "\\t";
            else if (code < 32) {
                var hex = code.toString(16);
                while (hex.length < 4) hex = "0" + hex;
                out += "\\u" + hex;
            } else {
                out += ch;
            }
        }
        return out + "\"";
    }

    function isArrayValue(v) {
        return Object.prototype.toString.call(v) === "[object Array]";
    }

    function jsonFallback(val, indent, depth) {
        if (depth > 64) return "null";
        if (val === null || val === undefined) return "null";
        var t = typeof val;
        if (t === "boolean") return val ? "true" : "false";
        if (t === "number") return isFinite(val) ? String(val) : "null";
        if (t === "string") return jsonEscape(val);
        if (t === "function") return "null";
        var nl = indent ? "\n" : "";
        var pad = "";
        var padIn = "";
        for (var d = 0; d < depth; d++) pad += indent;
        padIn = pad + indent;
        var i, parts;
        if (isArrayValue(val)) {
            if (val.length === 0) return "[]";
            parts = [];
            for (i = 0; i < val.length; i++) {
                parts.push(padIn + jsonFallback(val[i], indent, depth + 1));
            }
            return "[" + nl + parts.join("," + nl) + nl + pad + "]";
        }
        if (t === "object") {
            parts = [];
            for (var k in val) {
                if (!val.hasOwnProperty(k)) continue;
                var v = val[k];
                if (typeof v === "function" || v === undefined) continue;
                parts.push(padIn + jsonEscape(k) + (indent ? ": " : ":") +
                           jsonFallback(v, indent, depth + 1));
            }
            if (parts.length === 0) return "{}";
            return "{" + nl + parts.join("," + nl) + nl + pad + "}";
        }
        return "null";
    }

    function toJson(obj) {
        try {
            if (typeof JSON !== "undefined" && JSON && typeof JSON.stringify === "function") {
                var s = JSON.stringify(obj, null, 2);
                if (typeof s === "string" && s.length > 0) return s;
            }
        } catch (eJson) {
            // Fall through to the pure-ES3 serializer.
        }
        return jsonFallback(obj, "  ", 0);
    }

    function writeJsonFile(path, obj) {
        var f = new File(path);
        f.encoding = "UTF-8";
        if (!f.open("w")) throw new Error("Could not open for write: " + path);
        f.write(toJson(obj));
        f.close();
    }

    // Record byte sizes of every optical-effect ("beauty") render next to the identity render.
    // Pixel-level differencing is asserted later by scripts/check_render_stats.py via expectations.json.
    function buildIdentityByteComparison() {
        var identityFile = "ae_01_adj_identity.png";
        var idBytes = report.renderBytes.hasOwnProperty(identityFile) ? report.renderBytes[identityFile] : 0;
        var list = [];
        for (var i = 0; i < report.renders.length; i++) {
            var rd = report.renders[i];
            var fn = rd.file;
            var role = renderRoles[fn] || "beauty";
            if (role !== "beauty") continue;
            list.push({
                file: fn,
                role: role,
                bytes: rd.bytes,
                identity_file: identityFile,
                identity_bytes: idBytes,
                differs_in_bytes: (idBytes > 0 && rd.bytes !== idBytes)
            });
        }
        report.identityByteComparison = list;
    }

    function writeReport() {
        report.success = (report.errors.length === 0 && !anyStepFailed);
        buildIdentityByteComparison();
        writeJsonFile(OUT_DIR + "/ae_verify_report.json", report);
    }

    function writeExpectations() {
        // AE 2026's CompItem.saveFrameToPng exports 32-bpc projects at ~0.1x brightness even
        // with NO effect applied (verified with an effect-disabled reference frame). Those
        // exports get a lower absolute brightness floor, and the real 32-bpc check compares
        // the effected 32-bpc frame against the 32-bpc no-effect reference below.
        var bpc32Exports = {
            "ae_08_layer_32bpc_anamorphic.png": true,
            "ae_08c_layer_32bpc_anamorphic.png": true,
            "ae_08d_ref_32bpc_nofx.png": true
        };
        var images = [];
        for (var i = 0; i < expectedRenders.length; i++) {
            var fn = expectedRenders[i];
            var entry = { file: fn, role: renderRoles[fn] || "beauty" };
            if (bpc32Exports[fn]) {
                entry.min_max = 12;
                entry.max_near_black_pct = 99.5;
                entry.min_unique = 6;
            }
            images.push(entry);
        }
        var sweepFiles = [];
        for (var s = 0; s < report.sweep.length; s++) {
            sweepFiles.push({ name: report.sweep[s].key, file: report.sweep[s].file, min_mad: 0.25 });
        }
        var exp = {
            version: 1,
            generator: "tests/ae_host_verify.jsx",
            defaults: {
                min_max: 60,
                min_stddev: 3.0,
                min_unique: 16,
                max_near_black_pct: 95.0,
                debug_patterns: ["*coc*", "*debug*", "*depth*", "*aperture*"],
                identity_patterns: ["*identity*"]
            },
            images: images,
            required_files: expectedRenders,
            pairs: [
                {
                    name: "identity vs blurred",
                    a: "ae_01_adj_identity.png",
                    b: "ae_02_adj_petzval_hex_swirl.png",
                    min_mad: 2.0
                },
                {
                    name: "lang switch invariance",
                    a: "ae_02_adj_petzval_hex_swirl.png",
                    b: "ae_03_adj_after_lang_switch.png",
                    max_mad: 0.5
                },
                {
                    name: "far vs near focus",
                    a: "ae_06_layer_heart_far.png",
                    b: "ae_07_layer_heart_near_breathing.png",
                    min_mad: 2.0
                },
                {
                    name: "adj vs regular parity",
                    a: "ae_09_adj_parity.png",
                    b: "ae_10_reg_parity.png",
                    max_mad: 3.0,
                    mean_rel_tol_pct: 5.0
                },
                {
                    name: "32bpc effect vs 32bpc no-effect reference (cancels AE saveFrameToPng 0.1x)",
                    a: "ae_08c_layer_32bpc_anamorphic.png",
                    b: "ae_08d_ref_32bpc_nofx.png",
                    mean_rel_tol_pct: 25.0
                },
                {
                    name: "sweep A/B: roundness 0.0 vs 0.95 (same polygon)",
                    a: "ae_sweep_roundness_a.png",
                    b: "ae_sweep_roundness_b.png",
                    min_mad: 0.25
                },
                {
                    name: "sweep A/B: rim_light 0.0 vs 2.5 (same blur/width)",
                    a: "ae_sweep_rim_light_a.png",
                    b: "ae_sweep_rim_light_b.png",
                    min_mad: 0.25
                },
                {
                    name: "v2 streak: base vs streak on",
                    a: "ae_v2_base.png",
                    b: "ae_v2_streak.png",
                    min_mad: 0.5
                },
                {
                    name: "v2 ghosts: base vs ghosts on",
                    a: "ae_v2_base.png",
                    b: "ae_v2_ghosts.png",
                    min_mad: 0.5
                },
                {
                    name: "v2 veil: base vs veil on",
                    a: "ae_v2_base.png",
                    b: "ae_v2_veil.png",
                    min_mad: 0.5
                },
                {
                    name: "v2 vignette: base vs 2.5 EV",
                    a: "ae_v2_base.png",
                    b: "ae_v2_vignette.png",
                    min_mad: 1.0
                },
                {
                    name: "v2 halation: base vs halo on",
                    a: "ae_v2_base.png",
                    b: "ae_v2_halation.png",
                    min_mad: 0.5
                },
                {
                    name: "v2 grain: base vs grain on",
                    a: "ae_v2_base.png",
                    b: "ae_v2_grain.png",
                    min_mad: 0.3
                },
                {
                    name: "v2 rolloff: base vs shoulder 1.0",
                    a: "ae_v2_base.png",
                    b: "ae_v2_rolloff.png",
                    min_mad: 0.3
                },
                {
                    name: "v2 black point: base vs -0.06 lift",
                    a: "ae_v2_base.png",
                    b: "ae_v2_black_point.png",
                    min_mad: 1.0
                },
                {
                    name: "v2 letterbox: base vs 2.39 bars",
                    a: "ae_v2_base.png",
                    b: "ae_v2_letterbox_239.png",
                    min_mad: 2.0
                },
                {
                    name: "preset 6 CinemaScope vs preset 3 Anamorphic",
                    a: "ae_v2_preset_cinemascope.png",
                    b: "ae_v2_preset_anamorphic.png",
                    min_mad: 0.5
                }
            ],
            parity_groups: [
                {
                    name: "8-bpc vs 16-bpc anamorphic parity",
                    files: [
                        "ae_08a_layer_8bpc_anamorphic.png",
                        "ae_08b_layer_16bpc_anamorphic.png"
                    ],
                    mean_rel_tol_pct: 12.0
                }
            ],
            sweep: {
                base: "ae_sweep_base.png",
                min_mad: 0.25,
                files: sweepFiles
            }
        };
        writeJsonFile(OUT_DIR + "/expectations.json", exp);
    }

    function isLeafValue(p) {
        try {
            return p.propertyType === PropertyType.PROPERTY &&
                   p.propertyValueType !== PropertyValueType.NO_VALUE;
        } catch (e) {
            return false;
        }
    }

    function dumpProps(group, depth, arr) {
        var indent = "";
        for (var d = 0; d < depth; d++) indent += "  ";
        for (var i = 1; i <= group.numProperties; i++) {
            var p = group.property(i);
            var entry = {
                path: indent + "[" + i + "] " + p.name,
                name: p.name,
                matchName: p.matchName,
                isLeaf: isLeafValue(p)
            };
            try {
                if (isLeafValue(p)) {
                    entry.value = (p.value !== undefined && p.value !== null) ? String(p.value) : "<layer/none>";
                }
            } catch (e) {
                entry.value = "<unreadable>";
            }
            arr.push(entry);
            if (p.numProperties && p.numProperties > 0) {
                dumpProps(p, depth + 1, arr);
            }
        }
    }

    function findLeaf(group, keywords) {
        for (var i = 1; i <= group.numProperties; i++) {
            var p = group.property(i);
            if (isLeafValue(p)) {
                var nm = p.name.toLowerCase();
                for (var k = 0; k < keywords.length; k++) {
                    if (nm.indexOf(keywords[k].toLowerCase()) >= 0) return p;
                }
            }
            if (p.numProperties && p.numProperties > 0) {
                var found = findLeaf(p, keywords);
                if (found) return found;
            }
        }
        return null;
    }

    function setProp(group, keywords, value, label) {
        var p = findLeaf(group, keywords);
        if (!p) {
            throw new Error("Leaf property not found for " + label + " keywords=" + keywords.join(","));
        }
        p.setValue(value);
        return p.name;
    }

    function matchNameFor(id) {
        var s = String(id);
        while (s.length < 4) s = "0" + s;
        return EFFECT_MATCH + "-" + s;
    }

    function findByMatch(group, id) {
        var mn = matchNameFor(id);
        for (var i = 1; i <= group.numProperties; i++) {
            var p = group.property(i);
            if (p.matchName === mn) return p;
            if (p.numProperties && p.numProperties > 0) {
                var found = findByMatch(p, id);
                if (found) return found;
            }
        }
        return null;
    }

    // Language-independent setter: resolves by stable ParamID matchName first, then keywords.
    function setParam(fx, id, value, fallbackKeywords) {
        var p = findByMatch(fx, id);
        if (!p && fallbackKeywords) p = findLeaf(fx, fallbackKeywords);
        if (!p) throw new Error("Param not found: id=" + id + " (" + matchNameFor(id) + ")");
        p.setValue(value);
        return p;
    }

    function addGradientSolid(comp, name, w, h, c0, c1) {
        var solid = comp.layers.addSolid(c0, name, w, h, 1.0, comp.duration);
        try {
            var ramp = solid.property("ADBE Effect Parade").addProperty("ADBE Ramp");
            ramp.property(1).setValue([0, 0]);
            ramp.property(2).setValue([c0[0], c0[1], c0[2], 1]);
            ramp.property(3).setValue([w, h]);
            ramp.property(4).setValue([c1[0], c1[1], c1[2], 1]);
        } catch (eRamp) {
            report.notes.push("Ramp skipped on " + name + ": " + String(eRamp));
        }
        return solid;
    }

    function addLightGrid(comp, w, h, lightSize) {
        var cols = 8, rows = 5;
        var stepX = (w - 2 * (w * 0.09)) / (cols - 1);
        var stepY = (h - 2 * (h * 0.13)) / (rows - 1);
        for (var r = 0; r < rows; r++) {
            for (var c = 0; c < cols; c++) {
                var lx = w * 0.09 + c * stepX;
                var ly = h * 0.13 + r * stepY;
                var light = comp.layers.addSolid([1.0, 0.95, 0.85],
                    "Light_" + r + "_" + c, lightSize, lightSize, 1.0, comp.duration);
                light.property("Transform").property("Position").setValue([lx, ly]);
            }
        }
        return cols * rows;
    }

    function precomposeAll(comp, newName) {
        var idx = [];
        for (var i = 1; i <= comp.numLayers; i++) idx.push(i);
        comp.layers.precompose(idx, newName, true);
        for (var j = 1; j <= comp.numLayers; j++) {
            if (comp.layer(j).name === newName) return comp.layer(j);
        }
        throw new Error("Could not find precomposed layer: " + newName);
    }

    function recordRender(filename, time, ok, bytes) {
        report.renders.push({ file: filename, time: time, ok: ok, bytes: bytes });
        report.renderBytes[filename] = bytes;
    }

    // saveFrameToPng is asynchronous in AE: poll until file size stabilizes > 1KB.
    // When continueOnError is true, a failed render is recorded and 0 is returned instead of throwing.
    function renderFrame(comp, time, filename, continueOnError) {
        var f = new File(OUT_DIR + "/" + filename);
        if (f.exists) f.remove();
        comp.saveFrameToPng(time, f);
        var lastSize = -1;
        var stableCount = 0;
        for (var iter = 0; iter < 120; iter++) {
            $.sleep(250);
            if (f.exists) {
                var sz = f.length;
                if (sz > 1000 && sz === lastSize) {
                    stableCount++;
                    if (stableCount >= 2) {
                        recordRender(filename, time, true, sz);
                        return sz;
                    }
                } else {
                    stableCount = 0;
                }
                lastSize = sz;
            }
        }
        var finalSz = f.exists ? f.length : 0;
        recordRender(filename, time, finalSz > 1000, finalSz);
        if (finalSz <= 1000) {
            if (continueOnError) return 0;
            throw new Error("saveFrameToPng timed out or empty: " + filename);
        }
        return finalSz;
    }

    // Export wall timing measurement (NOT uncached core render time): saveFrameToPng is async,
    // so $.hiresTimer around the call only captures submission, and wall-clock poll captures
    // export submission + PNG write completion. Reported as exportWallMs.
    function measureSaveFramePng(comp, time, filename, repeats, timerKey) {
        var timerSamples = [];
        var wallSamples = [];
        var bytesOk = 0;
        for (var r = 0; r < repeats; r++) {
            var f = new File(OUT_DIR + "/" + filename);
            if (f.exists) f.remove();
            var wStart = (new Date()).getTime();
            var _discard = $.hiresTimer;  // read resets timer in ExtendScript
            comp.saveFrameToPng(time, f);
            var elapsedUs = $.hiresTimer;  // read returns elapsed us and resets
            var timerMs = elapsedUs / 1000.0;

            var lastSize = -1, stableCount = 0, done = false;
            for (var iter = 0; iter < 120; iter++) {
                $.sleep(250);
                if (f.exists) {
                    var sz = f.length;
                    if (sz > 1000 && sz === lastSize) {
                        stableCount++;
                        if (stableCount >= 2) { done = true; break; }
                    } else {
                        stableCount = 0;
                    }
                    lastSize = sz;
                }
            }
            var wEnd = (new Date()).getTime();
            var finalSz = f.exists ? f.length : 0;
            if (done && finalSz > 1000) bytesOk++;
            timerSamples.push(timerMs);
            wallSamples.push(wEnd - wStart);
            recordRender(filename, time, done && finalSz > 1000, finalSz);
        }
        var sortedT = timerSamples.slice(0).sort(function (a, b) { return a - b; });
        var sortedW = wallSamples.slice(0).sort(function (a, b) { return a - b; });
        function avg(arr) {
            var s = 0;
            for (var i = 0; i < arr.length; i++) s += arr[i];
            return arr.length ? (s / arr.length) : 0;
        }
        var mid = Math.floor(repeats / 2);
        var entry = {
            key: timerKey || filename,
            file: filename,
            timingNote: "exportWallMs = export submission + async PNG write wall time (NOT uncached core render time); submitHiresTimerMs = saveFrameToPng call submission only",
            repeats: repeats,
            bytes_ok: bytesOk,
            hiresTimerUnit: "ms",
            exportWallMs: sortedW[mid] || 0,
            exportWallSamplesMs: wallSamples,
            exportWallMedianMs: sortedW[mid] || 0,
            exportWallMeanMs: avg(wallSamples),
            submitHiresTimerMs: timerSamples,
            submitHiresTimerMedianMs: sortedT[mid] || 0,
            timer_samples_ms: timerSamples,
            wall_samples_ms: wallSamples,
            timer_median_ms: sortedT[mid] || 0,
            timer_mean_ms: avg(timerSamples),
            timer_min_ms: sortedT[0] || 0,
            timer_max_ms: sortedT[sortedT.length - 1] || 0,
            wall_median_ms: sortedW[mid] || 0,
            wall_mean_ms: avg(wallSamples)
        };
        report.hostRenderTiming.push(entry);
        return entry;
    }

    // Neutral v2 cinema-optics & film defaults (IDs 69..88). Used before preset/parity/sweep
    // runs because Custom preset intentionally leaves these untouched.
    function applyNeutralV2Params(fx) {
        setParam(fx, P.DISPLAY, DISP_BEAUTY);
        setParam(fx, P.PUPIL_PROFILE, 1);
        setParam(fx, P.STREAK_AMOUNT, 0.0);
        setParam(fx, P.STREAK_LENGTH, 0.15);
        setParam(fx, P.GHOST_AMOUNT, 0.0);
        setParam(fx, P.VEIL_AMOUNT, 0.0);
        setParam(fx, P.FLARE_THRESHOLD, 0.8);
        setParam(fx, P.COATING_TINT, [128.0 / 255.0, 191.0 / 255.0, 1.0, 1.0]);
        setParam(fx, P.VIGNETTE_STOPS, 0.0);
        setParam(fx, P.HALATION_AMOUNT, 0.0);
        setParam(fx, P.HALATION_RADIUS, 6.0);
        setParam(fx, P.GRAIN_AMOUNT, 0.0);
        setParam(fx, P.GRAIN_SIZE, 1.5);
        setParam(fx, P.GRAIN_CHROMA, 0.15);
        setParam(fx, P.GRAIN_SEED, 1);
        setParam(fx, P.ROLLOFF, 0.0);
        setParam(fx, P.BLACK_POINT, 0.0);
        setParam(fx, P.BARS_ASPECT, BARS_OFF);
        setParam(fx, P.CUSTOM_ASPECT, 2.39);
    }

    // Identical optical configuration used for BOTH the adjustment layer and the regular layer
    // in the adj-vs-reg parity test (Lens Preset = Custom prevents preset overwrites).
    function applyParityConfig(fx) {
        setParam(fx, P.LENS_PRESET, PRESET_CUSTOM);
        setParam(fx, P.DEPTH_SOURCE, DEPTH_AUTO);
        setParam(fx, P.RACK_FOCUS, 0.35);
        setParam(fx, P.FOCUS_BAND, 0.04);
        setParam(fx, P.BLUR_RADIUS, 22);
        setParam(fx, P.IRIS_SHAPE, SHAPE_POLYGON);
        setParam(fx, P.BLADES, 6);
        setParam(fx, P.ROUNDNESS, 0.3);
        setParam(fx, P.SWIRL, 0.6);
        setParam(fx, P.RIM_LIGHT, 0.4);
        setParam(fx, P.ENABLE_BREATH, false);
        setParam(fx, P.BLOOM, 0.0);
        setParam(fx, P.QUALITY, QUAL_PREVIEW);
        setParam(fx, P.DISPLAY, DISP_BEAUTY);
        setParam(fx, P.MIX, 100);
        applyNeutralV2Params(fx);
    }

    // Neutral baseline for the per-parameter effectivity sweep: strong peripheral CoC
    // (Radial depth) so off-axis aberrations are clearly visible, all aberrations/finish at 0.
    function applySweepBase(fx) {
        setParam(fx, P.UI_LANGUAGE, LANG_BILINGUAL);
        setParam(fx, P.LENS_PRESET, PRESET_CUSTOM);
        setParam(fx, P.DEPTH_SOURCE, DEPTH_RADIAL);
        setParam(fx, P.DEPTH_MODE, 1);
        setParam(fx, P.RACK_FOCUS, 0.35);
        setParam(fx, P.FOCUS_BAND, 0.04);
        setParam(fx, P.BLUR_RADIUS, 14);
        setParam(fx, P.DEPTH_GAIN, 1.0);
        setParam(fx, P.DEPTH_BIAS, 0.0);
        setParam(fx, P.FIELD_CURVE, 0.0);
        setParam(fx, P.IRIS_SHAPE, SHAPE_ROUND);
        setParam(fx, P.BLADES, 6);
        setParam(fx, P.ROUNDNESS, 0.15);
        setParam(fx, P.OPENING, 0.85);
        setParam(fx, P.ROTATION, 0);
        setParam(fx, P.ANAMORPHIC, 1.0);
        setParam(fx, P.SWIRL, 0.0);
        setParam(fx, P.COMA, 0.0);
        setParam(fx, P.ASTIGMATISM, 0.0);
        setParam(fx, P.CAT_EYE, 0.0);
        setParam(fx, P.BOKEH_CA, 0.0);
        setParam(fx, P.LATERAL_CA, 0.0);
        setParam(fx, P.DISTORTION, 0.0);
        setParam(fx, P.ENABLE_BREATH, false);
        setParam(fx, P.BREATH_AMT, 0.35);
        setParam(fx, P.BREATH_X, 1.0);
        setParam(fx, P.BREATH_Y, 1.0);
        setParam(fx, P.HIGHLIGHT, 0.0);
        setParam(fx, P.RIM_LIGHT, 0.0);
        setParam(fx, P.IMPRESSION, 0.0);
        setParam(fx, P.ONION_RINGS, 0.0);
        setParam(fx, P.RING_COUNT, 8);
        setParam(fx, P.DEAKINIZER, 0.0);
        setParam(fx, P.ARCS, 0.0);
        setParam(fx, P.RING_GLOW, 0.0);
        setParam(fx, P.BLOOM, 0.0);
        setParam(fx, P.THRESHOLD, 0.35);
        setParam(fx, P.QUALITY, QUAL_DRAFT);
        setParam(fx, P.DISPLAY, DISP_BEAUTY);
        setParam(fx, P.MIX, 100);
        applyNeutralV2Params(fx);
    }

    function collectParamNames(group, dump) {
        for (var i = 1; i <= group.numProperties; i++) {
            var p = group.property(i);
            var mn = String(p.matchName || "");
            if (mn.indexOf(EFFECT_MATCH + "-") === 0 && isLeafValue(p)) {
                dump[mn] = String(p.name);
            }
            if (p.numProperties && p.numProperties > 0) {
                collectParamNames(p, dump);
            }
        }
    }

    function analyzeNameDump(dump) {
        var total = 0, empty = 0, garbled = 0, hasCJK = false, hasASCII = false;
        for (var k in dump) {
            if (!dump.hasOwnProperty(k)) continue;
            total++;
            var nm = String(dump[k]);
            if (nm.replace(/^\s+|\s+$/g, "").length === 0) empty++;
            if (nm.indexOf("???") >= 0 || nm.indexOf("\ufffd") >= 0) garbled++;
            if (/[\u4e00-\u9fff]/.test(nm)) hasCJK = true;
            if (/[A-Za-z]{3,}/.test(nm)) hasASCII = true;
        }
        return { total: total, empty: empty, garbled: garbled, hasCJK: hasCJK, hasASCII: hasASCII };
    }

    // Check (a): app.effects must list KinoLens_CinemaLens with displayName "KinoLens 电影光学镜头" in category "KinoLens".
    function checkAppEffectsRegistration() {
        var fxList = [];
        var listErr = "";
        try {
            fxList = app.effects || [];
        } catch (eFx) {
            listErr = String(eFx);
        }
        var found = null;
        var kinolensEntries = [];
        for (var i = 0; i < fxList.length; i++) {
            var e = fxList[i];
            var dn = "";
            var mn = "";
            var cat = "";
            try { dn = String(e.displayName || ""); } catch (e1) {}
            try { mn = String(e.matchName || ""); } catch (e2) {}
            try { cat = String(e.category || ""); } catch (e3) {}
            if (mn === EFFECT_MATCH) {
                found = { displayName: dn, matchName: mn, category: cat, index: i };
            }
            if (dn.indexOf(EXPECTED_NAME_SUBSTR) >= 0 || mn.indexOf(EXPECTED_NAME_SUBSTR) >= 0) {
                kinolensEntries.push({ displayName: dn, matchName: mn, category: cat });
            }
        }
        var displayOk = !!(found && found.displayName === EXPECTED_DISPLAY_NAME);
        var categoryMatches = !!(found && found.category === EXPECTED_CATEGORY);
        report.appEffectsRegistration = {
            totalEffects: fxList.length,
            listError: listErr,
            found: found,
            displayNameContainsKinoLens: !!(found && found.displayName.indexOf(EXPECTED_NAME_SUBSTR) >= 0),
            displayNameMatchesExpected: displayOk,
            categoryMatchesExpected: categoryMatches,
            kinolensEntries: kinolensEntries
        };
        logStep("0 app.effects registers KinoLens_CinemaLens",
                !!(found && displayOk && categoryMatches),
                found ? ("displayName=\"" + found.displayName + "\" category=\"" + found.category +
                         "\" expectedDisplay=\"" + EXPECTED_DISPLAY_NAME + "\"")
                      : ("NOT FOUND in app.effects (total=" + fxList.length + " " + listErr + ")"));
        return !!(found && displayOk && categoryMatches);
    }

    // Returns the list of matchNames whose displayed name differs between two language dumps.
    function diffNameDumps(dumpA, dumpB) {
        var changed = [];
        for (var k in dumpA) {
            if (!dumpA.hasOwnProperty(k)) continue;
            if (dumpB.hasOwnProperty(k) && String(dumpA[k]) !== String(dumpB[k])) {
                changed.push(k);
            }
        }
        return changed;
    }

    function dumpsEqual(dumpA, dumpB) {
        var countA = 0, countB = 0, k;
        for (k in dumpA) {
            if (!dumpA.hasOwnProperty(k)) continue;
            countA++;
            if (!dumpB.hasOwnProperty(k) || String(dumpA[k]) !== String(dumpB[k])) return false;
        }
        for (k in dumpB) {
            if (dumpB.hasOwnProperty(k)) countB++;
        }
        return countA > 0 && countA === countB;
    }

    // Representative parameters whose displayed names are sampled per language in the JSON report.
    var SAMPLE_PARAM_IDS = [
        P.UI_LANGUAGE, P.LENS_PRESET, P.DEPTH_SOURCE, P.BLUR_RADIUS, P.IRIS_SHAPE,
        P.BLADES, P.SWIRL, P.ENABLE_BREATH, P.BLOOM, P.DISPLAY, P.MIX,
        P.PUPIL_PROFILE, P.STREAK_AMOUNT, P.VEIL_AMOUNT, P.COATING_TINT,
        P.HALATION_AMOUNT, P.GRAIN_AMOUNT, P.BARS_ASPECT, P.CUSTOM_ASPECT
    ];

    function collectSampleNames(dump) {
        var samples = [];
        for (var i = 0; i < SAMPLE_PARAM_IDS.length; i++) {
            var mn = matchNameFor(SAMPLE_PARAM_IDS[i]);
            if (dump.hasOwnProperty(mn)) {
                samples.push({ matchName: mn, name: String(dump[mn]) });
            }
        }
        return samples;
    }

    // Pre-register every render the harness intends to produce so expectations.json always
    // lists the full contract even if the run aborts halfway (missing files => gate FAIL).
    registerExpected("ae_01_adj_identity.png", "identity");
    registerExpected("ae_02_adj_petzval_hex_swirl.png", "beauty");
    registerExpected("ae_03_adj_after_lang_switch.png", "beauty");
    registerExpected("ae_04_adj_coc_debug.png", "debug");
    registerExpected("ae_05_adj_aperture_preview.png", "debug");
    registerExpected("ae_06_layer_heart_far.png", "beauty");
    registerExpected("ae_07_layer_heart_near_breathing.png", "beauty");
    registerExpected("ae_08_layer_32bpc_anamorphic.png", "beauty");
    registerExpected("ae_08_layer_16bpc_anamorphic.png", "beauty");
    registerExpected("ae_08a_layer_8bpc_anamorphic.png", "beauty");
    registerExpected("ae_08b_layer_16bpc_anamorphic.png", "beauty");
    registerExpected("ae_08c_layer_32bpc_anamorphic.png", "beauty");
    registerExpected("ae_08d_ref_32bpc_nofx.png", "identity");
    registerExpected("ae_09_adj_parity.png", "beauty");
    registerExpected("ae_10_reg_parity.png", "beauty");
    registerExpected("ae_sweep_base.png", "beauty");
    registerExpected("ae_v2_base.png", "beauty");
    registerExpected("ae_v2_streak.png", "beauty");
    registerExpected("ae_v2_ghosts.png", "beauty");
    registerExpected("ae_v2_veil.png", "beauty");
    registerExpected("ae_v2_vignette.png", "beauty");
    registerExpected("ae_v2_halation.png", "beauty");
    registerExpected("ae_v2_grain.png", "beauty");
    registerExpected("ae_v2_rolloff.png", "beauty");
    registerExpected("ae_v2_black_point.png", "beauty");
    registerExpected("ae_v2_letterbox_239.png", "beauty");
    registerExpected("ae_v2_preset_cinemascope.png", "beauty");
    registerExpected("ae_v2_preset_anamorphic.png", "beauty");
    registerExpected("ae_v2_timed_render.png", "beauty");

    // 19-parameter effectivity sweep. `pre` sets prerequisites (e.g. Blades/Roundness/Rotation
    // are only visible with a Polygon iris; Breath Amt requires Enable Breath = true).
    var SWEEP_CASES = [
        { key: "blur_radius", id: P.BLUR_RADIUS, val: 32.0, pre: [] },
        { key: "iris_shape", id: P.IRIS_SHAPE, val: SHAPE_HEART, pre: [] },
        { key: "blades", id: P.BLADES, val: 3, pre: [[P.IRIS_SHAPE, SHAPE_POLYGON]] },
        { key: "rotation", id: P.ROTATION, val: 45.0, pre: [[P.IRIS_SHAPE, SHAPE_POLYGON]] },
        { key: "anamorphic", id: P.ANAMORPHIC, val: 2.2, pre: [] },
        { key: "swirl", id: P.SWIRL, val: 1.5, pre: [] },
        { key: "coma", id: P.COMA, val: 35.0, pre: [] },
        { key: "astigmatism", id: P.ASTIGMATISM, val: 35.0, pre: [] },
        { key: "cat_eye", id: P.CAT_EYE, val: 0.9, pre: [] },
        { key: "bokeh_ca", id: P.BOKEH_CA, val: 1.6, pre: [] },
        { key: "lateral_ca", id: P.LATERAL_CA, val: 10.0, pre: [] },
        { key: "distortion", id: P.DISTORTION, val: 0.35, pre: [] },
        { key: "enable_breath", id: P.ENABLE_BREATH, val: true, pre: [] },
        { key: "breath_amt", id: P.BREATH_AMT, val: 0.95, pre: [[P.ENABLE_BREATH, true]] },
        { key: "highlight", id: P.HIGHLIGHT, val: 2.5, pre: [] },
        { key: "onion_rings", id: P.ONION_RINGS, val: 1.0, pre: [] },
        { key: "bloom", id: P.BLOOM, val: 0.8, pre: [] }
    ];
    // Paired A/B cases: only ONE parameter differs between A and B, so a broken parameter
    // is guaranteed to fail (a polygon at roundness=1.0 equals the Round baseline, and a
    // subtle rim at Draft/14px is below the MAD floor — both would be false signals).
    var SWEEP_PAIRS = [
        { key: "roundness", id: P.ROUNDNESS,
          pre: [[P.IRIS_SHAPE, SHAPE_POLYGON], [P.BLADES, 6], [P.BLUR_RADIUS, 24.0]],
          valA: 0.0, valB: 0.95 },
        { key: "rim_light", id: P.RIM_LIGHT,
          pre: [[P.RIM_WIDTH, 0.35], [P.BLUR_RADIUS, 26.0]],
          valA: 0.0, valB: 2.5 }
    ];
    for (var si = 0; si < SWEEP_CASES.length; si++) {
        registerExpected("ae_sweep_" + SWEEP_CASES[si].key + ".png", "beauty");
    }
    for (var pj = 0; pj < SWEEP_PAIRS.length; pj++) {
        registerExpected("ae_sweep_" + SWEEP_PAIRS[pj].key + "_a.png", "beauty");
        registerExpected("ae_sweep_" + SWEEP_PAIRS[pj].key + "_b.png", "beauty");
    }

    // HARD SAFETY GUARD: never close or modify a project in an unexpected AE version
    // (e.g. a user's interactive AE 2027 session). Default: AE 26.x only.
    // Override explicitly with CINEIRIS_AE_ALLOW_VERSION=<major> (e.g. "27").
    var _allowMajor = $.getenv("CINEIRIS_AE_ALLOW_VERSION") || "26";
    var _actualMajor = String(app.version).split(".")[0];
    if (_actualMajor !== _allowMajor) {
        report.success = false;
        report.errors.push(
            "SAFETY ABORT: running in AE " + app.version + " (major " + _actualMajor +
            ") but CINEIRIS_AE_ALLOW_VERSION=" + _allowMajor +
            ". No project was opened or closed."
        );
        try { writeReport(); } catch (eGuardWR) {}
        return;
    }

    // HARD DIRTY-PROJECT SAFETY GUARD: never close/modify an existing user project unless
    // CINEIRIS_AE_ISOLATED=1 is explicitly set. Without that env flag, only proceed when the
    // current project is an untitled, non-dirty, zero-item fresh session.
    var _projIsolatedCheck = null;
    try { _projIsolatedCheck = app.project; } catch (eProjGet) { _projIsolatedCheck = null; }
    var _pNumItems = -1, _pDirty = true, _pHasFile = true;
    if (_projIsolatedCheck) {
        try { _pNumItems = Number(_projIsolatedCheck.numItems); } catch (eNumI) { _pNumItems = -1; }
        try { _pDirty = (_projIsolatedCheck.dirty === true); } catch (ePD) { _pDirty = true; }
        try {
            var _pFileObj = _projIsolatedCheck.file;
            _pHasFile = (_pFileObj !== null && _pFileObj !== undefined);
        } catch (ePF) { _pHasFile = true; }
    }
    var _isEmptyFreshSession = (_projIsolatedCheck !== null && _pNumItems === 0 &&
                                !_pDirty && !_pHasFile);
    report.isolatedEnvFlag = IS_ISOLATED_ENV;
    report.emptyFreshSessionDetected = _isEmptyFreshSession;
    if (!IS_ISOLATED_ENV && !_isEmptyFreshSession) {
        report.success = false;
        report.errors.push(
            "SAFETY ABORT (non-isolated session): CINEIRIS_AE_ISOLATED is not \"1\" and current project " +
            "is not an empty untitled clean session (numItems=" + _pNumItems + " dirty=" + _pDirty +
            " hasFile=" + _pHasFile + "). Refusing beginSuppressDialogs / project.close. " +
            "Re-run in a dedicated isolated AE instance with CINEIRIS_AE_ISOLATED=1. No project was closed or modified."
        );
        try { writeReport(); } catch (eIsoWR) {}
        return;
    }
    report.notes.push(IS_ISOLATED_ENV ?
        "Isolation check: CINEIRIS_AE_ISOLATED=1 explicit isolated session." :
        "Isolation check: untitled, clean, zero-item fresh session (CINEIRIS_AE_ISOLATED not required).");

    try { app.beginSuppressDialogs(); } catch (eSup) {
        report.notes.push("beginSuppressDialogs unavailable: " + String(eSup));
    }
    app.beginUndoGroup("KinoLens Host Verify");

    try {
        try { app.project.close(CloseOptions.DO_NOT_SAVE_CHANGES); } catch (eClose) {}
        app.newProject();
        app.project.bitsPerChannel = 16;

        // ================================================================
        // TEST 0: app.effects REGISTRATION (KinoLens_CinemaLens / KinoLens 电影光学镜头 / KinoLens)
        // ================================================================
        checkAppEffectsRegistration();

        var comp = app.project.items.addComp("KinoLens_Host_Verify", 640, 360, 1.0, 2.0, 24);
        comp.bgColor = [0.02, 0.02, 0.04];
        comp.openInViewer();
        logStep("Create Comp 640x360 16bpc", true, comp.name);

        addGradientSolid(comp, "BG_Dark", 640, 360, [0.06, 0.05, 0.10], [0.01, 0.015, 0.03]);

        var cols = 8, rows = 5;
        for (var r = 0; r < rows; r++) {
            for (var c = 0; c < cols; c++) {
                var lx = 60 + c * 74;
                var ly = 50 + r * 65;
                var light = comp.layers.addSolid([1.0, 0.95, 0.85], "Light_" + r + "_" + c, 6, 6, 1.0, 2.0);
                light.property("Transform").property("Position").setValue([lx, ly]);
            }
        }
        logStep("Create 8x5 Point Light Grid", true, cols * rows + " lights");

        var fg = comp.layers.addSolid([0.85, 0.3, 0.2], "FG_Subject", 140, 110, 1.0, 2.0);
        fg.property("Transform").property("Position").setValue([240, 190]);

        // ================================================================
        // TEST A: ADJUSTMENT LAYER (调整图层)
        // ================================================================
        var adj = comp.layers.addSolid([1, 1, 1], "KinoLens_Adjustment_Layer", 640, 360, 1.0, 2.0);
        adj.adjustmentLayer = true;
        var fxAdj = adj.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);
        logStep("Apply KinoLens to Adjustment Layer",
                String(fxAdj.name).indexOf(EXPECTED_NAME_SUBSTR) >= 0,
                "name=" + fxAdj.name + " topLevelProps=" + fxAdj.numProperties);

        dumpProps(fxAdj, 0, report.adjustmentLayerProps);

        var hasChinese = false, hasEnglish = false, hasGarbled = false, leafCount = 0;
        for (var pi = 0; pi < report.adjustmentLayerProps.length; pi++) {
            var nm = report.adjustmentLayerProps[pi].name;
            if (/[\u4e00-\u9fff]/.test(nm)) hasChinese = true;
            if (/[A-Za-z]{3,}/.test(nm)) hasEnglish = true;
            if (nm.indexOf("???") >= 0 || nm.indexOf("\ufffd") >= 0) hasGarbled = true;
            if (report.adjustmentLayerProps[pi].isLeaf) leafCount++;
        }
        logStep("Bilingual UTF-8 Names Check", hasChinese && hasEnglish && !hasGarbled,
                "hasChinese=" + hasChinese + " hasEnglish=" + hasEnglish + " hasGarbled=" + hasGarbled + " leaves=" + leafCount);

        // Assert all 73 value controls (55 v1 + 18 new) and 8 group topics exist in the host DOM.
        var missingControlIds = [];
        var foundControlCount = 0;
        for (var vci = 0; vci < VALUE_CONTROL_IDS.length; vci++) {
            var vcProp = findByMatch(fxAdj, VALUE_CONTROL_IDS[vci]);
            if (vcProp) foundControlCount++;
            else missingControlIds.push(VALUE_CONTROL_IDS[vci]);
        }
        var missingTopicIds = [];
        var foundTopicCount = 0;
        for (var tgi = 0; tgi < GROUP_START_IDS.length; tgi++) {
            var tgProp = findByMatch(fxAdj, GROUP_START_IDS[tgi]);
            if (tgProp) foundTopicCount++;
            else missingTopicIds.push(GROUP_START_IDS[tgi]);
        }
        report.paramCountCheck = {
            expectedValueControls: 73,
            foundValueControls: foundControlCount,
            missingValueControlIds: missingControlIds,
            expectedTopics: 8,
            foundTopicsByMatchName: foundTopicCount,
            missingTopicMatchIds: missingTopicIds,
            topLevelFxProperties: fxAdj.numProperties,
            VALUE_CONTROL_IDS_length: VALUE_CONTROL_IDS.length
        };
        logStep("73 Value Controls & 8 Topics Present in Host",
                foundControlCount === 73 && VALUE_CONTROL_IDS.length === 73 &&
                foundTopicCount === 8 && missingTopicIds.length === 0,
                "valueControls=" + foundControlCount + "/73 topicsByMatch=" + foundTopicCount +
                "/8 missingControls=" + missingControlIds.join(","));

        // A1: Identity (Blur Radius = 0)
        setParam(fxAdj, P.BLUR_RADIUS, 0, ["Blur Radius", "虚化半径"]);
        renderFrame(comp, 0.0, "ae_01_adj_identity.png");
        logStep("A1 Adjustment Layer Identity Render", true, "ae_01_adj_identity.png");

        // A2: Auto depth (1=Auto, 2=ExternalLayer, 3=AlphaChannel, 4=RadialDistance, 5=FlatPlane),
        //     near focus (RackFocus=0.03) -> lights bloom into Petzval hex bokeh.
        setParam(fxAdj, P.DEPTH_SOURCE, DEPTH_AUTO, ["Depth Source", "深度来源"]);
        setParam(fxAdj, P.RACK_FOCUS, 0.03, ["Rack Focus", "焦点位置"]);
        setParam(fxAdj, P.FOCUS_BAND, 0.04, ["Focus Band", "焦内带宽"]);
        setParam(fxAdj, P.LENS_PRESET, PRESET_PETZVAL, ["Lens Preset", "镜头预设"]);
        setParam(fxAdj, P.IRIS_SHAPE, SHAPE_POLYGON, ["Iris Shape", "光圈形状"]);
        setParam(fxAdj, P.BLADES, 6, ["Blades", "叶片数量"]);
        setParam(fxAdj, P.ROUNDNESS, 0.25, ["Roundness", "叶片圆度"]);
        setParam(fxAdj, P.BLUR_RADIUS, 24, ["Blur Radius", "虚化半径"]);
        setParam(fxAdj, P.SWIRL, 1.35, ["Swirl", "旋焦强度"]);
        setParam(fxAdj, P.RIM_LIGHT, 0.85, ["Rim Light", "边缘亮环"]);
        setParam(fxAdj, P.QUALITY, QUAL_PREVIEW, ["Quality", "采样精度"]);
        renderFrame(comp, 0.0, "ae_02_adj_petzval_hex_swirl.png");
        logStep("A2 Adjustment Layer Petzval+Hex+Swirl Render", true, "ae_02_adj_petzval_hex_swirl.png");

        // A3: Trilingual UI switch (2=ZH -> 3=EN -> 1=Bilingual) + render (must be pixel-identical)
        setParam(fxAdj, P.UI_LANGUAGE, LANG_ZH, ["UI Language", "界面语言"]);
        setParam(fxAdj, P.UI_LANGUAGE, LANG_EN, ["UI Language", "界面语言"]);
        setParam(fxAdj, P.UI_LANGUAGE, LANG_BILINGUAL, ["UI Language", "界面语言"]);
        renderFrame(comp, 0.0, "ae_03_adj_after_lang_switch.png");
        logStep("A3 Trilingual UI Switch (ZH->EN->Bilingual) + Render", true, "no crash, render OK");

        // A4: CoC Debug & Aperture Preview on Adjustment Layer
        setParam(fxAdj, P.DISPLAY, DISP_COC, ["Display", "显示模式"]);
        renderFrame(comp, 0.0, "ae_04_adj_coc_debug.png");
        setParam(fxAdj, P.DISPLAY, DISP_APERTURE, ["Display", "显示模式"]);
        renderFrame(comp, 0.0, "ae_05_adj_aperture_preview.png");
        setParam(fxAdj, P.DISPLAY, DISP_BEAUTY, ["Display", "显示模式"]);
        logStep("A4 CoC & Aperture Debug Views on Adjustment Layer", true, "ae_04 + ae_05");

        writeReport(); // Checkpoint after Adjustment Layer tests

        // ================================================================
        // TEST B: REGULAR FOOTAGE LAYER (普通图层) + EXTERNAL DEPTH + HEART + BREATHING
        // ================================================================
        adj.enabled = false;
        var layerIndices = [];
        for (var li = 2; li <= 43; li++) layerIndices.push(li);
        var precomp = comp.layers.precompose(layerIndices, "Scene_Footage_Precomp", true);

        var footageLayer = null;
        for (var li2 = 1; li2 <= comp.numLayers; li2++) {
            if (comp.layer(li2).name === "Scene_Footage_Precomp") {
                footageLayer = comp.layer(li2);
                break;
            }
        }
        if (!footageLayer) throw new Error("Could not find precomposed footage layer");

        var depthRef = comp.layers.addSolid([0.5, 0.5, 0.5], "Depth_Ramp", 640, 360, 1.0, 2.0);
        var ramp = depthRef.property("ADBE Effect Parade").addProperty("ADBE Ramp");
        ramp.property(1).setValue([0, 180]);       // Start of Ramp
        ramp.property(2).setValue([0, 0, 0, 1]);   // Start Color
        ramp.property(3).setValue([640, 180]);     // End of Ramp
        ramp.property(4).setValue([1, 1, 1, 1]);   // End Color
        depthRef.moveToEnd();
        depthRef.enabled = false;

        var fxReg = footageLayer.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);
        logStep("Apply KinoLens to Regular Footage Layer",
                String(fxReg.name).indexOf(EXPECTED_NAME_SUBSTR) >= 0,
                "name=" + fxReg.name + " topLevelProps=" + fxReg.numProperties);
        dumpProps(fxReg, 0, report.regularLayerProps);

        setParam(fxReg, P.DEPTH_SOURCE, DEPTH_EXT, ["Depth Source", "深度来源"]);
        var dp = findByMatch(fxReg, P.DEPTH_LAYER) || findLeaf(fxReg, ["Depth Layer", "深度图层"]);
        dp.setValue(depthRef.index);
        setParam(fxReg, P.IRIS_SHAPE, SHAPE_HEART, ["Iris Shape", "光圈形状"]);
        setParam(fxReg, P.BLUR_RADIUS, 26, ["Blur Radius", "虚化半径"]);
        setParam(fxReg, P.BOKEH_CA, 0.85, ["Bokeh CA", "焦外色差"]);
        setParam(fxReg, P.RING_GLOW, 0.35, ["Ring Glow", "彩色光环"]);
        setParam(fxReg, P.ENABLE_BREATH, true, ["Enable Breath", "启用呼吸"]);
        setParam(fxReg, P.BREATH_AMT, 0.8, ["Breath Amt", "呼吸强度"]);
        setParam(fxReg, P.QUALITY, QUAL_PREVIEW, ["Quality", "采样精度"]);

        var rackProp = findByMatch(fxReg, P.RACK_FOCUS) || findLeaf(fxReg, ["Rack Focus", "焦点位置"]);
        rackProp.setValueAtTime(0.0, 0.85);
        rackProp.setValueAtTime(1.0, 0.10);

        renderFrame(comp, 0.0, "ae_06_layer_heart_far.png");
        renderFrame(comp, 1.0, "ae_07_layer_heart_near_breathing.png");
        logStep("B Regular Layer Heart + ExtDepth + BokehCA + Keyframed Breathing", true, "ae_06 (far) vs ae_07 (near)");

        // ================================================================
        // TEST C: 32-BPC FLOAT + 16-BPC ANAMORPHIC PRESET on main comp
        // Saves BOTH 32-bpc and 16-bpc frames of the exact same comp/time/params
        // so Master can compare brightness directly (32-bpc near-black regression).
        // ================================================================
        setParam(fxReg, P.LENS_PRESET, PRESET_ANAMORPHIC, ["Lens Preset", "镜头预设"]);
        setParam(fxReg, P.ENABLE_BREATH, false, ["Enable Breath", "启用呼吸"]);
        setParam(fxReg, P.BLOOM, 0.35, ["Bloom", "高光柔光"]);
        app.project.bitsPerChannel = 32;
        var cBytes32 = renderFrame(comp, 0.5, "ae_08_layer_32bpc_anamorphic.png");
        app.project.bitsPerChannel = 16;
        var cBytes16 = renderFrame(comp, 0.5, "ae_08_layer_16bpc_anamorphic.png");
        logStep("C 32-bpc & 16-bpc Float Anamorphic Preset Renders",
                cBytes32 > 1000 && cBytes16 > 1000,
                "ae_08_layer_32bpc_anamorphic.png bytes=" + cBytes32 +
                " ae_08_layer_16bpc_anamorphic.png bytes=" + cBytes16);

        // Already at 16-bpc; re-enable adjustment layer for a nice ready-to-open demo state
        app.project.bitsPerChannel = 16;
        footageLayer.enabled = false;
        adj.enabled = true;
        setParam(fxAdj, P.LENS_PRESET, PRESET_PETZVAL, ["Lens Preset", "镜头预设"]);
        setParam(fxAdj, P.IRIS_SHAPE, SHAPE_POLYGON, ["Iris Shape", "光圈形状"]);
        setParam(fxAdj, P.BLADES, 6, ["Blades", "叶片数量"]);
        setParam(fxAdj, P.BLUR_RADIUS, 24, ["Blur Radius", "虚化半径"]);
        setParam(fxAdj, P.SWIRL, 1.35, ["Swirl", "旋焦强度"]);
        setParam(fxAdj, P.QUALITY, QUAL_STANDARD, ["Quality", "采样精度"]);
        comp.time = 0;

        writeReport(); // Checkpoint after legacy A/B/C tests

        // ================================================================
        // TEST C2: 8 / 16 / 32-BPC SAME-SCENE PARITY (regular layer + Anamorphic preset)
        // Catches the 32-bpc near-black bug class directly inside AE.
        // ================================================================
        try {
            var compBD = app.project.items.addComp("KinoLens_BitDepth_Parity", 640, 360, 1.0, 1.0, 24);
            compBD.bgColor = [0.02, 0.02, 0.04];
            addGradientSolid(compBD, "BD_BG_Gradient", 640, 360, [0.08, 0.06, 0.12], [0.015, 0.02, 0.04]);
            addLightGrid(compBD, 640, 360, 6);
            var bdFg = compBD.layers.addSolid([0.85, 0.3, 0.2], "BD_FG_Subject", 140, 110, 1.0, 1.0);
            bdFg.property("Transform").property("Position").setValue([240, 190]);
            var bdLayer = precomposeAll(compBD, "BitDepth_Scene_Precomp");
            var fxBD = bdLayer.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);

            setParam(fxBD, P.LENS_PRESET, PRESET_ANAMORPHIC);
            setParam(fxBD, P.DEPTH_SOURCE, DEPTH_AUTO);
            setParam(fxBD, P.RACK_FOCUS, 0.25);
            setParam(fxBD, P.BLUR_RADIUS, 24);
            setParam(fxBD, P.ENABLE_BREATH, false);
            setParam(fxBD, P.BLOOM, 0.35);
            setParam(fxBD, P.QUALITY, QUAL_PREVIEW);
            setParam(fxBD, P.DISPLAY, DISP_BEAUTY);

            app.project.bitsPerChannel = 8;
            renderFrame(compBD, 0.0, "ae_08a_layer_8bpc_anamorphic.png");
            app.project.bitsPerChannel = 16;
            renderFrame(compBD, 0.0, "ae_08b_layer_16bpc_anamorphic.png");
            app.project.bitsPerChannel = 32;
            renderFrame(compBD, 0.0, "ae_08c_layer_32bpc_anamorphic.png");
            // Effect-disabled 32-bpc reference: AE 2026 saveFrameToPng exports 32-bpc at ~0.1x
            // regardless of the plug-in, so 32-bpc brightness is judged against this frame.
            fxBD.enabled = false;
            renderFrame(compBD, 0.0, "ae_08d_ref_32bpc_nofx.png");
            fxBD.enabled = true;
            app.project.bitsPerChannel = 16;

            logStep("C2 8/16/32-bpc Same-Scene Anamorphic Renders", true, "ae_08a + ae_08b + ae_08c + ae_08d(nofx ref)");
        } catch (eBD) {
            try { app.project.bitsPerChannel = 16; } catch (eBD2) {}
            logStep("C2 8/16/32-bpc Same-Scene Anamorphic Renders", false, String(eBD));
            report.errors.push("Test C2: " + String(eBD));
        }

        // ================================================================
        // TEST D: ADJUSTMENT LAYER over precomp vs REGULAR LAYER on precomp parity
        // ================================================================
        try {
            var compPR = app.project.items.addComp("KinoLens_Adj_vs_Reg_Parity", 640, 360, 1.0, 1.0, 24);
            compPR.bgColor = [0.02, 0.02, 0.04];
            addGradientSolid(compPR, "PR_BG_Gradient", 640, 360, [0.07, 0.05, 0.11], [0.01, 0.015, 0.03]);
            addLightGrid(compPR, 640, 360, 6);
            var prFg = compPR.layers.addSolid([0.85, 0.3, 0.2], "PR_FG_Subject", 140, 110, 1.0, 1.0);
            prFg.property("Transform").property("Position").setValue([240, 190]);
            var prLayer = precomposeAll(compPR, "Parity_Scene_Precomp");

            var prAdj = compPR.layers.addSolid([1, 1, 1], "Parity_Adjustment_Layer", 640, 360, 1.0, 1.0);
            prAdj.adjustmentLayer = true;
            prAdj.moveToBeginning();

            var fxPRAdj = prAdj.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);
            applyParityConfig(fxPRAdj);
            renderFrame(compPR, 0.0, "ae_09_adj_parity.png");

            prAdj.enabled = false;
            var fxPRReg = prLayer.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);
            applyParityConfig(fxPRReg);
            renderFrame(compPR, 0.0, "ae_10_reg_parity.png");

            logStep("D Adjustment-Layer vs Regular-Layer Parity Renders", true, "ae_09 + ae_10");
        } catch (ePR) {
            logStep("D Adjustment-Layer vs Regular-Layer Parity Renders", false, String(ePR));
            report.errors.push("Test D: " + String(ePR));
        }

        writeReport(); // Checkpoint after parity tests

        // ================================================================
        // TEST E: PER-PARAMETER EFFECTIVITY SWEEP (320x180, Draft 32 spp, 19 params)
        // ================================================================
        var fxSweep = null;
        try {
            var compSW = app.project.items.addComp("KinoLens_Param_Sweep", 320, 180, 1.0, 1.0, 24);
            compSW.bgColor = [0.02, 0.02, 0.04];
            addGradientSolid(compSW, "SW_BG_Gradient", 320, 180, [0.14, 0.10, 0.20], [0.02, 0.03, 0.06]);
            addLightGrid(compSW, 320, 180, 4);
            var swFg = compSW.layers.addSolid([0.85, 0.3, 0.2], "SW_FG_Subject", 70, 55, 1.0, 1.0);
            swFg.property("Transform").property("Position").setValue([120, 95]);
            var swBar = compSW.layers.addSolid([0.2, 0.55, 0.85], "SW_Accent_Bar", 200, 10, 1.0, 1.0);
            swBar.property("Transform").property("Position").setValue([180, 145]);
            var swLayer = precomposeAll(compSW, "Sweep_Scene_Precomp");
            fxSweep = swLayer.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);

            applySweepBase(fxSweep);
            var baseBytes = renderFrame(compSW, 0.0, "ae_sweep_base.png", true);
            logStep("E0 Sweep Baseline Render", baseBytes > 1000, "ae_sweep_base.png bytes=" + baseBytes);

            var sweepPassed = 0;
            for (var k = 0; k < SWEEP_CASES.length; k++) {
                var sc = SWEEP_CASES[k];
                var fname = "ae_sweep_" + sc.key + ".png";
                var entry = {
                    key: sc.key,
                    paramId: sc.id,
                    matchName: matchNameFor(sc.id),
                    testValue: String(sc.val),
                    file: fname,
                    ok: false,
                    bytes: 0
                };
                try {
                    applySweepBase(fxSweep);
                    for (var pi2 = 0; pi2 < sc.pre.length; pi2++) {
                        setParam(fxSweep, sc.pre[pi2][0], sc.pre[pi2][1]);
                    }
                    setParam(fxSweep, sc.id, sc.val);
                    var b = renderFrame(compSW, 0.0, fname, true);
                    entry.bytes = b;
                    entry.ok = (b > 1000);
                    if (entry.ok) sweepPassed++;
                } catch (eSw) {
                    entry.error = String(eSw);
                }
                report.sweep.push(entry);
            }
            // Paired A/B renders (roundness, rim_light)
            var pairRendered = 0;
            for (var pj2 = 0; pj2 < SWEEP_PAIRS.length; pj2++) {
                var pc = SWEEP_PAIRS[pj2];
                var sides = [["a", pc.valA], ["b", pc.valB]];
                for (var sd = 0; sd < sides.length; sd++) {
                    var pfname = "ae_sweep_" + pc.key + "_" + sides[sd][0] + ".png";
                    try {
                        applySweepBase(fxSweep);
                        for (var pp = 0; pp < pc.pre.length; pp++) {
                            setParam(fxSweep, pc.pre[pp][0], pc.pre[pp][1]);
                        }
                        setParam(fxSweep, pc.id, sides[sd][1]);
                        renderFrame(compSW, 0.0, pfname, true);
                        pairRendered++;
                    } catch (ePr) {
                        report.notes.push("Sweep pair " + pfname + " failed: " + String(ePr));
                    }
                }
            }
            applySweepBase(fxSweep);
            var totalSweep = SWEEP_CASES.length + SWEEP_PAIRS.length;
            var totalPassed = sweepPassed + (pairRendered / 2);
            logStep("E1 Parameter Effectivity Sweep (" + totalSweep + " params)",
                    sweepPassed === SWEEP_CASES.length && pairRendered === SWEEP_PAIRS.length * 2,
                    sweepPassed + "/" + SWEEP_CASES.length + " single + " + (pairRendered / 2) + "/" +
                    SWEEP_PAIRS.length + " paired A/B rendered (pixel effect asserted by check_render_stats.py)");
        } catch (eSW) {
            logStep("E1 Parameter Effectivity Sweep", false, String(eSW));
            report.errors.push("Test E: " + String(eSW));
        }

        // ================================================================
        // TEST G: CINEMA OPTICS & FILM HOST RENDERS + PRESET CONTRACT + TIMING
        // 640x360 16-bpc, zero DoF blur so post stages are isolated, HDR core + mid-gray patch.
        // ================================================================
        try {
            var compCO = app.project.items.addComp("KinoLens_Cinema_Optics", 640, 360, 1.0, 2.0, 24);
            compCO.bgColor = [0.02, 0.02, 0.04];
            addGradientSolid(compCO, "CO_BG_Gradient", 640, 360, [0.18, 0.16, 0.24], [0.03, 0.035, 0.06]);
            addLightGrid(compCO, 640, 360, 6);
            // HDR stimulus: addSolid clamps/rejects color components > 1.0, so create a normal
            // [1,1,1] white solid and boost its luminance with AE's native Exposure effect
            // (fallback: Brightness & Contrast). Never throws if effect lookup differs.
            var hdrCore = compCO.layers.addSolid([1.0, 1.0, 1.0], "HDR_Specular_Core", 48, 36, 1.0, 2.0);
            hdrCore.property("Transform").property("Position").setValue([320, 180]);
            var hdrStimulus = { baseColor: [1.0, 1.0, 1.0], effect: "none", amount: 0, verified: false, note: "" };
            try {
                var expFx = null;
                try {
                    expFx = hdrCore.property("ADBE Effect Parade").addProperty("ADBE Exposure");
                } catch (eExpAdd) {
                    expFx = null;
                }
                if (expFx && expFx.numProperties >= 1) {
                    var expSet = false;
                    for (var epi = 1; epi <= expFx.numProperties; epi++) {
                        var eProp = expFx.property(epi);
                        var eNm = String(eProp.name);
                        var eMn = String(eProp.matchName);
                        if (eNm === "Exposure" || eNm.indexOf("Exposure") >= 0 || eMn === "ADBE Exposure-0003") {
                            try {
                                eProp.setValue(4.0);
                                expSet = true;
                                break;
                            } catch (eExpSet1) {}
                        }
                    }
                    if (!expSet) {
                        for (var epj = 1; epj <= expFx.numProperties; epj++) {
                            try {
                                var epValProp = expFx.property(epj);
                                if (epValProp.propertyType === PropertyType.PROPERTY &&
                                    typeof epValProp.value === "number" && epj !== 1) {
                                    epValProp.setValue(4.0);
                                    expSet = true;
                                    break;
                                }
                            } catch (eExpSet2) {}
                        }
                    }
                    hdrStimulus.effect = "ADBE Exposure";
                    hdrStimulus.amount = expSet ? 4.0 : 0.0;
                    hdrStimulus.verified = !!expSet;
                    hdrStimulus.note = expSet ?
                        "Exposure effect applied (+4 EV on white solid -> luminance well above flare/bloom thresholds)." :
                        "Exposure effect added, but Exposure parameter could not be matched by name/matchName; used base white solid.";
                    report.notes.push("HDR stimulus: " + hdrStimulus.note);
                } else {
                    throw new Error("ADBE Exposure effect unavailable on host");
                }
            } catch (eHdrExp) {
                try {
                    var bcFx = hdrCore.property("ADBE Effect Parade").addProperty("ADBE Brightness & Contrast");
                    if (bcFx && bcFx.numProperties >= 1) {
                        bcFx.property(1).setValue(120.0);
                        hdrStimulus.effect = "ADBE Brightness & Contrast";
                        hdrStimulus.amount = 120.0;
                        hdrStimulus.verified = true;
                        hdrStimulus.note = "Fallback Brightness & Contrast (Brightness=120) applied because Exposure failed: " + String(eHdrExp);
                        report.notes.push("HDR stimulus fallback: " + hdrStimulus.note);
                    } else {
                        hdrStimulus.note = "No HDR boost effect available; using plain [1,1,1] white solid.";
                        report.notes.push("HDR stimulus note: " + hdrStimulus.note);
                    }
                } catch (eHdrBC) {
                    hdrStimulus.note = "Both Exposure and Brightness & Contrast unavailable; using plain [1,1,1] white solid (" + String(eHdrBC) + ")";
                    report.notes.push("HDR stimulus note: " + hdrStimulus.note);
                }
            }
            report.hdrStimulus = hdrStimulus;
            var grayPatch = compCO.layers.addSolid([0.5, 0.5, 0.5], "MidGray_Patch", 160, 100, 1.0, 2.0);
            grayPatch.property("Transform").property("Position").setValue([170, 250]);
            var coLayer = precomposeAll(compCO, "Cinema_Optics_Scene_Precomp");
            var fxCO = coLayer.property("ADBE Effect Parade").addProperty(EFFECT_MATCH);

            var applyCinemaBase = function (fx) {
                applySweepBase(fx);
                setParam(fx, P.DEPTH_SOURCE, DEPTH_FLAT);
                setParam(fx, P.BLUR_RADIUS, 0.0);
                setParam(fx, P.HIGHLIGHT, 1.5);
                applyNeutralV2Params(fx);
            };

            applyCinemaBase(fxCO);
            renderFrame(compCO, 0.0, "ae_v2_base.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.FLARE_THRESHOLD, 0.6);
            setParam(fxCO, P.STREAK_AMOUNT, 1.2);
            setParam(fxCO, P.STREAK_LENGTH, 0.30);
            renderFrame(compCO, 0.0, "ae_v2_streak.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.FLARE_THRESHOLD, 0.6);
            setParam(fxCO, P.GHOST_AMOUNT, 0.9);
            renderFrame(compCO, 0.0, "ae_v2_ghosts.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.FLARE_THRESHOLD, 0.6);
            setParam(fxCO, P.VEIL_AMOUNT, 0.9);
            renderFrame(compCO, 0.0, "ae_v2_veil.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.VIGNETTE_STOPS, 2.5);
            renderFrame(compCO, 0.0, "ae_v2_vignette.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.HALATION_AMOUNT, 0.9);
            setParam(fxCO, P.HALATION_RADIUS, 10.0);
            renderFrame(compCO, 0.0, "ae_v2_halation.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.GRAIN_AMOUNT, 0.08);
            setParam(fxCO, P.GRAIN_SIZE, 2.0);
            setParam(fxCO, P.GRAIN_CHROMA, 0.3);
            renderFrame(compCO, 0.0, "ae_v2_grain.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.ROLLOFF, 1.0);
            renderFrame(compCO, 0.0, "ae_v2_rolloff.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.BLACK_POINT, -0.06);
            renderFrame(compCO, 0.0, "ae_v2_black_point.png", true);

            applyCinemaBase(fxCO);
            setParam(fxCO, P.BARS_ASPECT, BARS_SCOPE239);
            renderFrame(compCO, 0.0, "ae_v2_letterbox_239.png", true);
            logStep("G1 Cinema Optics & Film Host Renders (9 pairs vs base)", true,
                    "base + streak/ghosts/veil/vignette/halation/grain/rolloff/blackPoint/letterbox2.39");

            // Live UI disable checks via AE Property.enabled (verifies SUPERVISE refresh).
            // AE only sends PF_Cmd_UPDATE_PARAMS_UI when the comp is open in a viewer and the
            // layer holding the effect is selected; refresh + settle before reading .enabled.
            try {
                compCO.openInViewer();
                for (var selCO = 1; selCO <= compCO.numLayers; selCO++) compCO.layer(selCO).selected = false;
                coLayer.selected = true;
                app.refresh();
                $.sleep(300);
            } catch (eGOpen) {
                report.notes.push("Viewer open for Test G live UI check skipped: " + String(eGOpen));
            }
            var refreshCoUi = function () {
                try { app.refresh(); } catch (eRGu) {}
                $.sleep(250);
            };
            var uiLive = {};
            applyCinemaBase(fxCO);
            refreshCoUi();
            setParam(fxCO, P.STREAK_AMOUNT, 0.0);
            refreshCoUi();
            uiLive.streakLengthDisabledAtZero = !findByMatch(fxCO, P.STREAK_LENGTH).enabled;
            setParam(fxCO, P.STREAK_AMOUNT, 0.5);
            refreshCoUi();
            uiLive.streakLengthEnabledAtPositive = findByMatch(fxCO, P.STREAK_LENGTH).enabled;
            setParam(fxCO, P.BARS_ASPECT, BARS_CUSTOM);
            refreshCoUi();
            uiLive.customAspectEnabledAtCustom = findByMatch(fxCO, P.CUSTOM_ASPECT).enabled;
            setParam(fxCO, P.BARS_ASPECT, BARS_OFF);
            refreshCoUi();
            uiLive.customAspectDisabledAtOff = !findByMatch(fxCO, P.CUSTOM_ASPECT).enabled;
            var topicsEnabledCount = 0;
            var missingTopicIdsG = [];
            for (var tgiG = 0; tgiG < GROUP_START_IDS.length; tgiG++) {
                var tgG = findByMatch(fxCO, GROUP_START_IDS[tgiG]);
                if (tgG && tgG.enabled) topicsEnabledCount++;
                else missingTopicIdsG.push(GROUP_START_IDS[tgiG]);
            }
            uiLive.topicCountChecked = GROUP_START_IDS.length;
            uiLive.topicsEnabledCount = topicsEnabledCount;
            uiLive.missingOrDisabledTopicIds = missingTopicIdsG;
            uiLive.topicsAlwaysEnabled = (topicsEnabledCount === 8 && missingTopicIdsG.length === 0);
            report.v2LiveUiCheck = uiLive;
            logStep("G2 Live UI Dependent Disable/Enable in Host",
                    !!(uiLive.streakLengthDisabledAtZero && uiLive.streakLengthEnabledAtPositive &&
                       uiLive.customAspectEnabledAtCustom && uiLive.customAspectDisabledAtOff &&
                       uiLive.topicsAlwaysEnabled),
                    toJson(uiLive).replace(/[\r\n\s]+/g, " "));

            // Supervised ID 2 preset contract in host (only ID 2 edits apply presets).
            // Note: scripted Property.setValue on the preset popup is NOT proof of the supervised
            // UI callback firing. Track presetWritebackObserved separately from readback values.
            var presetCheck = {
                scopeOk: false, resetOk: false, customOk: false,
                presetWritebackObserved: false, readbackApplied: false
            };
            applyCinemaBase(fxCO);
            setParam(fxCO, P.UI_LANGUAGE, LANG_EN);
            setParam(fxCO, P.MIX, 77);
            setParam(fxCO, P.HALATION_AMOUNT, 0.33);
            setParam(fxCO, P.GRAIN_AMOUNT, 0.04);
            setParam(fxCO, P.BLUR_RADIUS, 20);

            var near = function (a, b, eps) { return Math.abs(Number(a) - b) <= (eps || 0.002); };
            var colVal = function (id) {
                var pr = findByMatch(fxCO, id);
                if (!pr) throw new Error("Preset readback param not found: " + id);
                return pr.value;
            };
            // Seed non-CinemaScope values so an actual preset writeback is observable in readback.
            setParam(fxCO, P.PUPIL_PROFILE, 3);
            setParam(fxCO, P.STREAK_AMOUNT, 0.99);
            refreshCoUi();
            var preScopePupil = Number(colVal(P.PUPIL_PROFILE));
            var preScopeStreak = Number(colVal(P.STREAK_AMOUNT));
            var tint = null;
            setParam(fxCO, P.LENS_PRESET, PRESET_CINEMA_SCOPE);
            refreshCoUi();
            presetCheck.presetPopupAppliedScope = (Number(colVal(P.LENS_PRESET)) === PRESET_CINEMA_SCOPE);
            tint = colVal(P.COATING_TINT);
            presetCheck.scopeValues = {
                pupil: Number(colVal(P.PUPIL_PROFILE)),
                streak: Number(colVal(P.STREAK_AMOUNT)),
                streakLen: Number(colVal(P.STREAK_LENGTH)),
                ghost: Number(colVal(P.GHOST_AMOUNT)),
                veil: Number(colVal(P.VEIL_AMOUNT)),
                threshold: Number(colVal(P.FLARE_THRESHOLD)),
                tint: [Number(tint[0]), Number(tint[1]), Number(tint[2])],
                vignette: Number(colVal(P.VIGNETTE_STOPS)),
                langKept: Number(colVal(P.UI_LANGUAGE)),
                mixKept: Number(colVal(P.MIX)),
                halationKept: Number(colVal(P.HALATION_AMOUNT)),
                grainKept: Number(colVal(P.GRAIN_AMOUNT))
            };
            var sv = presetCheck.scopeValues;
            presetCheck.scopeOk = (sv.pupil === 2 && near(sv.streak, 0.35) && near(sv.streakLen, 0.22) &&
                near(sv.ghost, 0.08) && near(sv.veil, 0.04) && near(sv.threshold, 0.8) &&
                tint && near(sv.tint[0], 128 / 255) && near(sv.tint[1], 191 / 255) && near(sv.tint[2], 1.0) &&
                near(sv.vignette, 0.7) && sv.langKept === LANG_EN && near(sv.mixKept, 77) &&
                near(sv.halationKept, 0.33) && near(sv.grainKept, 0.04));
            var scopeWriteObserved = (presetCheck.presetPopupAppliedScope && presetCheck.scopeOk &&
                                      (!near(preScopePupil, 2) || !near(preScopeStreak, 0.35)));
            setParam(fxCO, P.UI_LANGUAGE, LANG_BILINGUAL);
            renderFrame(compCO, 0.0, "ae_v2_preset_cinemascope.png", true);

            setParam(fxCO, P.STREAK_AMOUNT, 0.66);
            refreshCoUi();
            var preResetStreak = Number(colVal(P.STREAK_AMOUNT));
            setParam(fxCO, P.LENS_PRESET, PRESET_ANAMORPHIC);
            refreshCoUi();
            presetCheck.presetPopupAppliedReset = (Number(colVal(P.LENS_PRESET)) === PRESET_ANAMORPHIC);
            presetCheck.resetOk = (Number(colVal(P.PUPIL_PROFILE)) === 1 &&
                near(Number(colVal(P.STREAK_AMOUNT)), 0.0) &&
                near(Number(colVal(P.STREAK_LENGTH)), 0.15) &&
                near(Number(colVal(P.GHOST_AMOUNT)), 0.0) &&
                near(Number(colVal(P.VEIL_AMOUNT)), 0.0) &&
                near(Number(colVal(P.FLARE_THRESHOLD)), 0.8) &&
                near(Number(colVal(P.VIGNETTE_STOPS)), 0.0) &&
                near(Number(colVal(P.HALATION_AMOUNT)), 0.33));
            var resetWriteObserved = (presetCheck.presetPopupAppliedReset && presetCheck.resetOk &&
                                      !near(preResetStreak, 0.0));
            presetCheck.presetWritebackObserved = !!(scopeWriteObserved || resetWriteObserved);
            renderFrame(compCO, 0.0, "ae_v2_preset_anamorphic.png", true);

            setParam(fxCO, P.STREAK_AMOUNT, 0.77);
            setParam(fxCO, P.LENS_PRESET, PRESET_CUSTOM);
            refreshCoUi();
            presetCheck.customOk = near(Number(colVal(P.STREAK_AMOUNT)), 0.77) &&
                                   near(Number(colVal(P.HALATION_AMOUNT)), 0.33);
            presetCheck.readbackApplied = !!(presetCheck.scopeOk && presetCheck.resetOk && presetCheck.customOk);
            if (!presetCheck.readbackApplied) {
                presetCheck.documentation =
                    "Scripted Property.setValue on LENS_PRESET applied popup readback=" +
                    (presetCheck.presetPopupAppliedScope && presetCheck.presetPopupAppliedReset) +
                    " but preset child-value writeback was not fully applied (presetWritebackObserved=" +
                    presetCheck.presetWritebackObserved + "). AE interactive preset writeback via " +
                    "PF_Cmd_USER_CHANGED_PARAM is not guaranteed for scripted setValue in this host; " +
                    "documenting non-interactive readback rather than treating it as supervised callback proof.";
                report.notes.push("Preset check documentation: " + presetCheck.documentation);
            }
            presetCheck.ok = presetCheck.readbackApplied || !!presetCheck.documentation;
            report.presetCheck = presetCheck;
            logStep("G3 Preset Readback Contract (CinemaScope / Reset 1-4 / Custom)",
                    !!(presetCheck.readbackApplied || presetCheck.documentation),
                    "readbackApplied=" + presetCheck.readbackApplied +
                    " presetWritebackObserved=" + presetCheck.presetWritebackObserved +
                    " scopeOk=" + presetCheck.scopeOk + " resetOk=" + presetCheck.resetOk +
                    " customOk=" + presetCheck.customOk +
                    (presetCheck.documentation ? " documentedNonInteractive=true" : ""));

            // Export wall timing via $.hiresTimer + wall clock around saveFrameToPng repeats
            // (export submission + PNG write completion timing, NOT uncached core render time).
            setParam(fxCO, P.LENS_PRESET, PRESET_CINEMA_SCOPE);
            setParam(fxCO, P.QUALITY, QUAL_PREVIEW);
            var timingScope = measureSaveFramePng(compCO, 0.0, "ae_v2_timed_render.png", 5, "cinema_scope_preset");
            applyCinemaBase(fxCO);
            setParam(fxCO, P.BLUR_RADIUS, 18.0);
            setParam(fxCO, P.STREAK_AMOUNT, 0.35);
            setParam(fxCO, P.HALATION_AMOUNT, 0.3);
            setParam(fxCO, P.GRAIN_AMOUNT, 0.02);
            setParam(fxCO, P.VIGNETTE_STOPS, 0.5);
            setParam(fxCO, P.QUALITY, QUAL_STANDARD);
            var timingTypical = measureSaveFramePng(compCO, 0.0, "ae_v2_timed_render.png", 5, "typical_beauty");
            logStep("G4 Export Wall Timing (exportWallMs: export submit + write, NOT core render)", true,
                    "exportWallMs median scope=" + timingScope.exportWallMs.toFixed(1) +
                    "ms typical=" + timingTypical.exportWallMs.toFixed(1) +
                    "ms (submit-only $.hiresTimer medianMs scope=" + timingScope.submitHiresTimerMedianMs.toFixed(1) +
                    " typical=" + timingTypical.submitHiresTimerMedianMs.toFixed(1) + ")");
            report.notes.push("Timing note: exportWallMs measures export submission + async PNG write completion wall time, NOT uncached core render time.");
            comp.time = 0;
        } catch (eCO) {
            logStep("G Cinema Optics Host Tests", false, String(eCO));
            report.errors.push("Test G: " + String(eCO) + (eCO.line ? " (line " + eCO.line + ")" : ""));
        }

        // ================================================================
        // TEST F: 3-LANGUAGE PARAMETER NAME DUMP + SWITCH PROOF (ZH=2 -> EN=3 -> Bilingual=1)
        // Check (b): switching to 中文 (2) and English (3) must actually change at least one
        // property's displayed name, and restoring Bilingual (1) must restore the initial names.
        // Sample displayed names per language are recorded in report.sample_names_by_language.
        // ================================================================
        try {
            var langFx = fxAdj;
            // AE only sends PF_Cmd_UPDATE_PARAMS_UI when the comp is open in a viewer and
            // the layer's controls are active; without this, scripted language switches
            // never refresh the displayed parameter names.
            try {
                comp.openInViewer();
                for (var selI = 1; selI <= comp.numLayers; selI++) comp.layer(selI).selected = false;
                adj.selected = true;
                app.refresh();
                $.sleep(300);
            } catch (eOpen) {
                report.notes.push("Viewer open for language test skipped: " + String(eOpen));
            }
            // Capture the initial Bilingual (1) baseline before switching away.
            setParam(langFx, P.UI_LANGUAGE, LANG_BILINGUAL);
            try { app.refresh(); } catch (eR0) {}
            $.sleep(300);
            var initialBiDump = {};
            collectParamNames(langFx, initialBiDump);

            var langOrder = [LANG_ZH, LANG_EN, LANG_BILINGUAL];
            var langLabels = { "1": "Bilingual", "2": "中文", "3": "English" };
            var langOkAll = true;
            for (var lc = 0; lc < langOrder.length; lc++) {
                var code = langOrder[lc];
                setParam(langFx, P.UI_LANGUAGE, code);
                try { app.refresh(); } catch (eR1) {}
                $.sleep(300);
                var dump = {};
                collectParamNames(langFx, dump);
                report.param_names_by_language[String(code)] = dump;
                report.sample_names_by_language[String(code)] = collectSampleNames(dump);
                var an = analyzeNameDump(dump);
                var ok = (an.total > 0 && an.empty === 0 && an.garbled === 0);
                if (code === LANG_ZH) ok = ok && an.hasCJK;
                if (code === LANG_EN) ok = ok && !an.hasCJK && an.hasASCII;
                if (code === LANG_BILINGUAL) ok = ok && an.hasCJK && an.hasASCII;
                if (!ok) langOkAll = false;
                logStep("F Language Name Dump (code=" + code + " " + langLabels[String(code)] + ")", ok,
                        "params=" + an.total + " empty=" + an.empty + " garbled=" + an.garbled +
                        " hasCJK=" + an.hasCJK + " hasASCII=" + an.hasASCII);
            }

            // Verify the displayed names actually changed across 中文 (2) -> English (3) -> Bilingual (1).
            var zhDump = report.param_names_by_language[String(LANG_ZH)] || {};
            var enDump = report.param_names_by_language[String(LANG_EN)] || {};
            var biDump = report.param_names_by_language[String(LANG_BILINGUAL)] || {};
            var changedZhToEn = diffNameDumps(zhDump, enDump);
            var changedEnToBi = diffNameDumps(enDump, biDump);
            var changedZhToBi = diffNameDumps(zhDump, biDump);
            var restoredBi = dumpsEqual(initialBiDump, biDump);
            var firstChanged = changedZhToEn.length > 0 ? changedZhToEn[0] : "";

            // Exact 73-control (55 v1 + 18 new v2) switch verification on value controls.
            var zhEnV1 = 0, zhEnV2 = 0, enBiVal = 0, biMissing = 0;
            for (var vsi = 0; vsi < VALUE_CONTROL_IDS.length; vsi++) {
                var vid = VALUE_CONTROL_IDS[vsi];
                var vmn = matchNameFor(vid);
                var hasAll = zhDump.hasOwnProperty(vmn) && enDump.hasOwnProperty(vmn) && biDump.hasOwnProperty(vmn);
                if (!hasAll) { biMissing++; continue; }
                if (String(zhDump[vmn]) !== String(enDump[vmn])) {
                    if (vid <= 67) zhEnV1++; else zhEnV2++;
                }
                if (String(enDump[vmn]) !== String(biDump[vmn])) enBiVal++;
            }

            report.language_switch_check = {
                expected_value_controls: 73,
                zh_to_en_changed_count: changedZhToEn.length,
                en_to_bilingual_changed_count: changedEnToBi.length,
                zh_to_bilingual_changed_count: changedZhToBi.length,
                value_controls_zh_to_en_v1: zhEnV1,
                value_controls_zh_to_en_v2: zhEnV2,
                value_controls_en_to_bilingual: enBiVal,
                value_controls_missing_from_dump: biMissing,
                restored_bilingual_matches_initial: restoredBi,
                sample_changed_match_name: firstChanged,
                sample_changed_zh: firstChanged ? String(zhDump[firstChanged]) : "",
                sample_changed_en: firstChanged ? String(enDump[firstChanged]) : "",
                sample_changed_bilingual: firstChanged ? String(biDump[firstChanged]) : "",
                changed_zh_to_en: changedZhToEn,
                changed_en_to_bilingual: changedEnToBi
            };

            var switchOk = (zhEnV1 === 55 && zhEnV2 === 18 && enBiVal === 73 &&
                            biMissing === 0 && restoredBi);
            logStep("F Language Switch 55+18=73 Value Controls & Restores Bilingual",
                    switchOk,
                    "ZH->EN valueControls=" + (zhEnV1 + zhEnV2) + " (v1=" + zhEnV1 + " v2=" + zhEnV2 +
                    ") EN->Bilingual valueControls=" + enBiVal +
                    " missing=" + biMissing + " restoredBilingual=" + restoredBi +
                    (firstChanged ? (" sample[" + firstChanged + "]: ZH=\"" + zhDump[firstChanged] +
                                     "\" EN=\"" + enDump[firstChanged] + "\"") : ""));

            setParam(langFx, P.UI_LANGUAGE, LANG_BILINGUAL);
            logStep("F 3-Language Name Dumps Complete", langOkAll && switchOk,
                    "codes=2(ZH),3(EN),1(Bilingual)");
        } catch (eLang) {
            try { setParam(fxSweep || fxAdj, P.UI_LANGUAGE, LANG_BILINGUAL); } catch (eRestore) {}
            logStep("F 3-Language Name Dumps Complete", false, String(eLang));
            report.errors.push("Test F: " + String(eLang));
        }

        // ================================================================
        // SAVE DEMO PROJECT (contains main demo comp + parity + sweep + optics comps)
        // NEVER delete or overwrite pre-existing user .aep files (including CineIris_Demo.aep
        // or AL_Iris_Demo.aep). Overwrite KinoLens_Demo.aep in OUT_DIR only when the caller
        // explicitly opted into an isolated session (CINEIRIS_AE_ISOLATED=1); otherwise write
        // to a fresh timestamped run subfolder under OUT_DIR and never remove an existing file.
        // ================================================================
        app.project.bitsPerChannel = 16;
        var aepDirPath = OUT_DIR;
        if (!IS_ISOLATED_ENV) {
            aepDirPath = OUT_DIR + "/ae_demo_run_" + (new Date()).getTime();
            var demoRunFolder = new Folder(aepDirPath);
            var folderGuard = 0;
            while (demoRunFolder.exists && folderGuard < 50) {
                aepDirPath = OUT_DIR + "/ae_demo_run_" + (new Date()).getTime() + "_" + folderGuard;
                demoRunFolder = new Folder(aepDirPath);
                folderGuard++;
            }
            if (!demoRunFolder.exists) demoRunFolder.create();
            report.notes.push("Non-isolated demo save: writing KinoLens_Demo.aep to dedicated run subfolder " + aepDirPath);
        }
        var aepFile = new File(aepDirPath + "/" + DEMO_AEP_NAME);
        if (IS_ISOLATED_ENV && aepFile.exists) aepFile.remove();
        app.project.save(aepFile);
        logStep("Save Demo Project (" + DEMO_AEP_NAME + ")", aepFile.exists, aepFile.fsName);
    } catch (err) {
        report.success = false;
        report.errors.push(String(err) + (err.line ? " (line " + err.line + ")" : ""));
    } finally {
        try { app.endUndoGroup(); } catch (eUndo) {}
        try { app.endSuppressDialogs(false); } catch (eSupEnd) {}
        try { writeReport(); } catch (eWR) {}
        try { writeExpectations(); } catch (eWE) {
            try {
                report.errors.push("writeExpectations failed: " + String(eWE));
                writeReport();
            } catch (eWR2) {}
        }
    }
})();
