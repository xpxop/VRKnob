// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "vrknob/obj8.h"

#include "text_util.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <limits>
#include <map>

namespace vrknob {

using detail::offset_after_tokens;
using detail::parse_double;
using detail::parse_int;
using detail::split_ws;
using detail::trim;

// ---------------------------------------------------------------------------------------------
// DataRef

DataRef DataRef::parse(std::string_view token) {
    DataRef r;
    token = trim(token);
    if (token.empty() || token == "none" || token == "no_ref") return r;
    if (token.starts_with("CMND=")) {
        r.is_command = true;
        token.remove_prefix(5);
    }
    if (token.ends_with(']')) {
        const auto open = token.rfind('[');
        if (open != std::string_view::npos) {
            if (auto idx = parse_int(token.substr(open + 1, token.size() - open - 2))) {
                r.index = static_cast<int>(*idx);
                token = token.substr(0, open);
            }
        }
    }
    r.name = std::string(token);
    return r;
}

std::string DataRef::to_string() const {
    std::string s = is_command ? "CMND=" + name : name;
    if (index >= 0) s += std::format("[{}]", index);
    return s;
}

// ---------------------------------------------------------------------------------------------
// Manipulator grammar

namespace {

// Field kinds after the cursor token: n = number, d = dataref, c = command.
struct ManipSpec {
    std::string_view name;
    ManipType type;
    bool has_cursor;
    std::string_view fields;
};

constexpr std::array kManipSpecs{
    ManipSpec{"none", ManipType::None, false, ""},
    ManipSpec{"noop", ManipType::Noop, false, ""}, // optional dataref handled specially
    ManipSpec{"command", ManipType::Command, true, "c"},
    ManipSpec{"command_axis", ManipType::CommandAxis, true, "nnncc"},
    ManipSpec{"command_knob", ManipType::CommandKnob, true, "cc"},
    ManipSpec{"command_knob2", ManipType::CommandKnob2, true, "c"},
    ManipSpec{"command_switch_up_down", ManipType::CommandSwitchUpDown, true, "cc"},
    ManipSpec{"command_switch_up_down2", ManipType::CommandSwitchUpDown2, true, "c"},
    ManipSpec{"command_switch_left_right", ManipType::CommandSwitchLeftRight, true, "cc"},
    ManipSpec{"command_switch_left_right2", ManipType::CommandSwitchLeftRight2, true, "c"},
    ManipSpec{"axis_knob", ManipType::AxisKnob, true, "nnnnd"},
    ManipSpec{"axis_switch_up_down", ManipType::AxisSwitchUpDown, true, "nnnnd"},
    ManipSpec{"axis_switch_left_right", ManipType::AxisSwitchLeftRight, true, "nnnnd"},
    ManipSpec{"push", ManipType::Push, true, "nnd"},
    ManipSpec{"radio", ManipType::Radio, true, "nd"},
    ManipSpec{"toggle", ManipType::Toggle, true, "nnd"},
    ManipSpec{"delta", ManipType::Delta, true, "nnnnd"},
    ManipSpec{"wrap", ManipType::Wrap, true, "nnnnd"},
    ManipSpec{"drag_axis", ManipType::DragAxis, true, "nnnnnd"},
    ManipSpec{"drag_axis_pix", ManipType::DragAxisPix, true, "nnnnnd"},
    ManipSpec{"drag_xy", ManipType::DragXY, true, "nnnnnndd"},
    ManipSpec{"drag_rotate", ManipType::DragRotate, true, "nnnnnnnnnnnnndd"},
};

const ManipSpec* find_spec(std::string_view name) {
    for (const auto& s : kManipSpecs)
        if (s.name == name) return &s;
    return nullptr;
}

} // namespace

std::string_view to_string(ManipType t) {
    for (const auto& s : kManipSpecs)
        if (s.type == t) return s.name;
    return "unknown";
}

std::string Manipulator::label() const {
    if (!tooltip.empty()) return tooltip;
    if (!commands.empty()) return commands.front();
    if (!datarefs.empty()) return datarefs.front().to_string();
    return type_name;
}

// ---------------------------------------------------------------------------------------------
// Parser

namespace {

class Obj8Parser {
public:
    explicit Obj8Parser(Obj8& out) : out_(out) {}

    std::optional<ParseError> run(std::string_view text) {
        int header_lines = 0;
        std::optional<ParseError> err;
        detail::for_each_line(text, [&](std::string_view raw) {
            ++line_;
            if (err) return;
            const std::string_view line = trim(raw);
            if (line.empty() || line.front() == '#') return;
            if (header_lines < 3) { // "A"/"I", "800", "OBJ"
                err = check_header(header_lines++, line);
                return;
            }
            err = handle(line);
        });
        if (!err && header_lines < 3) err = ParseError{"truncated header", line_};
        if (!err && !open_keyframe_.empty()) warn("unterminated keyframe table at end of file");
        if (!err && !stack_.empty()) warn("unbalanced ANIM_begin at end of file");
        return err;
    }

private:
    Obj8& out_;
    int line_ = 0;
    std::vector<int> current_chain_;          // AnimOp indices in effect
    std::vector<std::size_t> stack_;          // current_chain_ size at each ANIM_begin
    std::map<std::vector<int>, int> chain_ids_{{{}, 0}};
    int current_manip_ = -1;
    int lod_ = 0;
    int lod_count_ = 0;
    bool draw_disabled_ = false;
    std::string open_keyframe_;               // "rotate" / "trans" while inside *_begin.._end

    void warn(std::string msg) { out_.warnings.push_back(std::format("line {}: {}", line_, msg)); }

    std::optional<ParseError> fail(std::string msg) const { return ParseError{std::move(msg), line_}; }

    std::optional<ParseError> check_header(int i, std::string_view line) {
        if (i == 0 && line != "A" && line != "I") return fail("not an OBJ file (expected A or I)");
        if (i == 1 && line != "800") return fail(std::format("unsupported OBJ version '{}'", line));
        if (i == 2 && line != "OBJ") return fail("not an OBJ file (expected OBJ)");
        return std::nullopt;
    }

    int chain_id() {
        auto [it, inserted] = chain_ids_.try_emplace(current_chain_, 0);
        if (inserted) {
            it->second = static_cast<int>(out_.chains.size());
            out_.chains.push_back(current_chain_);
        }
        return it->second;
    }

    int add_anim(AnimOp op) {
        op.line = line_;
        out_.anims.push_back(std::move(op));
        const int id = static_cast<int>(out_.anims.size() - 1);
        current_chain_.push_back(id);
        return id;
    }

    std::optional<double> num(const std::vector<std::string_view>& t, std::size_t i) {
        if (i >= t.size()) return std::nullopt;
        bool lenient = false;
        auto v = detail::parse_double_lenient(t[i], lenient);
        if (v && lenient) warn(std::format("malformed number '{}' read as {:g}", t[i], *v));
        return v;
    }

    bool nums(const std::vector<std::string_view>& t, std::size_t first, std::size_t n,
              std::vector<double>& outv) {
        outv.clear();
        for (std::size_t i = first; i < first + n; ++i) {
            auto v = num(t, i);
            if (!v) return false;
            outv.push_back(*v);
        }
        return true;
    }

    std::optional<ParseError> handle(std::string_view line) {
        const auto t = split_ws(line);
        const std::string_view cmd = t[0];

        if (cmd == "VT") return vertex(t);
        if (cmd == "IDX10" || cmd == "IDX") return index(t);
        if (cmd == "TRIS") return tris(t);
        if (cmd.starts_with("ANIM_")) return anim(cmd, t);
        if (cmd.starts_with("ATTR_manip_")) return manip(cmd.substr(11), t, line);
        if (cmd == "ATTR_axis_detent_range") return detent(t);
        if (cmd == "ATTR_axis_detented") {
            if (auto* m = manip_ref()) m->detented = true;
            return std::nullopt;
        }
        if (cmd == "ATTR_LOD") {
            lod_ = lod_count_++;
            // X-Plane resets attribute state at each LOD.
            current_manip_ = -1;
            draw_disabled_ = false;
            return std::nullopt;
        }
        if (cmd == "ATTR_draw_disable") draw_disabled_ = true;
        if (cmd == "ATTR_draw_enable") draw_disabled_ = false;
        return std::nullopt; // everything else (textures, lights, other ATTR_*) is irrelevant here
    }

    std::optional<ParseError> vertex(const std::vector<std::string_view>& t) {
        std::vector<double> v;
        if (!nums(t, 1, 3, v)) return fail("bad VT line");
        out_.vertices.push_back({v[0], v[1], v[2]});
        return std::nullopt;
    }

    std::optional<ParseError> index(const std::vector<std::string_view>& t) {
        for (std::size_t i = 1; i < t.size(); ++i) {
            auto v = parse_int(t[i]);
            if (!v || *v < 0) return fail("bad index");
            out_.indices.push_back(static_cast<std::uint32_t>(*v));
        }
        return std::nullopt;
    }

    std::optional<ParseError> tris(const std::vector<std::string_view>& t) {
        auto off = t.size() > 1 ? parse_int(t[1]) : std::nullopt;
        auto cnt = t.size() > 2 ? parse_int(t[2]) : std::nullopt;
        if (!off || !cnt || *off < 0 || *cnt < 0) return fail("bad TRIS line");
        TriBatch b;
        b.offset = static_cast<std::uint32_t>(*off);
        b.count = static_cast<std::uint32_t>(*cnt);
        b.chain = chain_id();
        b.manip = current_manip_;
        b.lod = lod_;
        b.draw_disabled = draw_disabled_;
        b.line = line_;
        out_.batches.push_back(b);
        return std::nullopt;
    }

    AnimOp* open_op() {
        if (open_keyframe_.empty() || current_chain_.empty()) return nullptr;
        return &out_.anims[static_cast<std::size_t>(current_chain_.back())];
    }

    std::optional<ParseError> anim(std::string_view cmd, const std::vector<std::string_view>& t) {
        std::vector<double> v;
        if (cmd == "ANIM_begin") {
            stack_.push_back(current_chain_.size());
            return std::nullopt;
        }
        if (cmd == "ANIM_end") {
            if (stack_.empty()) return fail("ANIM_end without ANIM_begin");
            current_chain_.resize(stack_.back());
            stack_.pop_back();
            return std::nullopt;
        }
        if (cmd == "ANIM_trans") {
            // ANIM_trans x1 y1 z1 x2 y2 z2 [v1 v2 dataref] -- without values it is a static offset.
            if (!nums(t, 1, 6, v)) return fail("bad ANIM_trans");
            AnimOp op;
            op.kind = AnimKind::Translate;
            op.key_offsets = {{v[0], v[1], v[2]}, {v[3], v[4], v[5]}};
            if (nums(t, 7, 2, v)) {
                op.key_values = {v[0], v[1]};
                op.dataref = t.size() > 9 ? DataRef::parse(t[9]) : DataRef{};
            } else {
                op.key_values = {0.0, 0.0};
            }
            add_anim(std::move(op));
            return std::nullopt;
        }
        if (cmd == "ANIM_rotate") {
            // ANIM_rotate ax ay az r1 r2 [v1 v2 dataref] -- without values it is a static rotation.
            if (!nums(t, 1, 5, v)) return fail("bad ANIM_rotate");
            AnimOp op;
            op.kind = AnimKind::Rotate;
            op.axis = {v[0], v[1], v[2]};
            op.key_angles = {v[3], v[4]};
            if (nums(t, 6, 2, v)) {
                op.key_values = {v[0], v[1]};
                op.dataref = t.size() > 8 ? DataRef::parse(t[8]) : DataRef{};
            } else {
                op.key_values = {0.0, 0.0};
            }
            add_anim(std::move(op));
            return std::nullopt;
        }
        if (cmd == "ANIM_trans_begin") {
            AnimOp op;
            op.kind = AnimKind::Translate;
            op.dataref = t.size() > 1 ? DataRef::parse(t[1]) : DataRef{};
            add_anim(std::move(op));
            open_keyframe_ = "trans";
            return std::nullopt;
        }
        if (cmd == "ANIM_rotate_begin") {
            if (!nums(t, 1, 3, v)) return fail("bad ANIM_rotate_begin");
            AnimOp op;
            op.kind = AnimKind::Rotate;
            op.axis = {v[0], v[1], v[2]};
            op.dataref = t.size() > 4 ? DataRef::parse(t[4]) : DataRef{};
            add_anim(std::move(op));
            open_keyframe_ = "rotate";
            return std::nullopt;
        }
        if (cmd == "ANIM_trans_key") {
            AnimOp* op = open_op();
            if (!op || open_keyframe_ != "trans") return fail("ANIM_trans_key outside table");
            if (!nums(t, 1, 4, v)) return fail("bad ANIM_trans_key");
            op->key_values.push_back(v[0]);
            op->key_offsets.push_back({v[1], v[2], v[3]});
            return std::nullopt;
        }
        if (cmd == "ANIM_rotate_key") {
            AnimOp* op = open_op();
            if (!op || open_keyframe_ != "rotate") return fail("ANIM_rotate_key outside table");
            if (!nums(t, 1, 2, v)) return fail("bad ANIM_rotate_key");
            op->key_values.push_back(v[0]);
            op->key_angles.push_back(v[1]);
            return std::nullopt;
        }
        if (cmd == "ANIM_trans_end" || cmd == "ANIM_rotate_end") {
            if (open_keyframe_.empty()) return fail(std::string(cmd) + " without begin");
            AnimOp* op = open_op();
            if (op && op->key_values.empty()) warn("empty keyframe table");
            open_keyframe_.clear();
            return std::nullopt;
        }
        if (cmd == "ANIM_keyframe_loop") {
            auto l = num(t, 1);
            if (!l) return fail("bad ANIM_keyframe_loop");
            if (!current_chain_.empty())
                out_.anims[static_cast<std::size_t>(current_chain_.back())].loop = *l;
            return std::nullopt;
        }
        if (cmd == "ANIM_hide" || cmd == "ANIM_show") {
            // ANIM_hide v1 v2 dataref
            if (!nums(t, 1, 2, v)) return fail(std::format("bad {}", cmd));
            AnimOp op;
            op.kind = cmd == "ANIM_hide" ? AnimKind::Hide : AnimKind::Show;
            op.range_lo = std::min(v[0], v[1]);
            op.range_hi = std::max(v[0], v[1]);
            op.dataref = t.size() > 3 ? DataRef::parse(t[3]) : DataRef{};
            add_anim(std::move(op));
            return std::nullopt;
        }
        warn(std::format("ignored {}", cmd));
        return std::nullopt;
    }

    Manipulator* manip_ref() {
        if (current_manip_ < 0) return nullptr;
        return &out_.manips[static_cast<std::size_t>(current_manip_)];
    }

    std::optional<ParseError> detent(const std::vector<std::string_view>& t) {
        std::vector<double> v;
        if (!nums(t, 1, 3, v)) return fail("bad ATTR_axis_detent_range");
        if (auto* m = manip_ref()) m->detents.push_back({v[0], v[1], v[2]});
        return std::nullopt;
    }

    std::optional<ParseError> manip(std::string_view name, const std::vector<std::string_view>& t,
                                    std::string_view line) {
        ++out_.manip_lines;

        // Modifiers of the current manipulator.
        if (name == "wheel") {
            auto d = num(t, 1);
            if (!d) return fail("bad ATTR_manip_wheel");
            if (auto* m = manip_ref()) m->wheel_delta = *d;
            else warn("ATTR_manip_wheel without manipulator");
            return std::nullopt;
        }
        if (name == "keyframe") {
            std::vector<double> v;
            if (!nums(t, 1, 2, v)) return fail("bad ATTR_manip_keyframe");
            if (auto* m = manip_ref()) m->keyframes.emplace_back(v[0], v[1]);
            else warn("ATTR_manip_keyframe without manipulator");
            return std::nullopt;
        }
        if (name == "none") {
            current_manip_ = -1;
            return std::nullopt;
        }

        Manipulator m;
        m.type_name = std::string(name);
        m.line = line_;
        const ManipSpec* spec = find_spec(name);
        std::size_t pos = 1;

        if (name == "noop") {
            // ATTR_manip_noop [dataref [tooltip...]]
            m.type = ManipType::Noop;
            if (t.size() > 1) {
                m.datarefs.push_back(DataRef::parse(t[1]));
                pos = 2;
            }
        } else if (!spec) {
            warn(std::format("unknown manipulator ATTR_manip_{}", name));
            m.type = ManipType::Unknown;
            pos = t.size();
        } else {
            m.type = spec->type;
            if (spec->has_cursor) {
                if (t.size() < 2) return fail(std::format("ATTR_manip_{}: missing cursor", name));
                m.cursor = std::string(t[1]);
                pos = 2;
            }
            for (char kind : spec->fields) {
                if (pos >= t.size())
                    return fail(std::format("ATTR_manip_{}: too few fields", name));
                const std::string_view tok = t[pos++];
                if (kind == 'n') {
                    auto v = parse_double(tok);
                    if (!v) return fail(std::format("ATTR_manip_{}: bad number '{}'", name, tok));
                    m.params.push_back(*v);
                } else if (kind == 'd') {
                    m.datarefs.push_back(DataRef::parse(tok));
                } else {
                    m.commands.emplace_back(tok);
                }
            }
        }
        m.tooltip = std::string(trim(line.substr(offset_after_tokens(line, pos))));
        out_.manips.push_back(std::move(m));
        current_manip_ = static_cast<int>(out_.manips.size() - 1);
        return std::nullopt;
    }
};

} // namespace

std::optional<ParseError> parse_obj8(std::string_view text, Obj8& out) {
    out = Obj8{};
    Obj8Parser parser(out);
    auto err = parser.run(text);
    if (err) return err;

    // Validate batches against index/vertex counts.
    for (const auto& b : out.batches) {
        if (static_cast<std::size_t>(b.offset) + b.count > out.indices.size())
            return ParseError{"TRIS range exceeds index count", b.line};
    }
    for (auto i : out.indices)
        if (i >= out.vertices.size()) return ParseError{"index exceeds vertex count", 0};
    return std::nullopt;
}

// ---------------------------------------------------------------------------------------------
// Evaluation

double zero_value(const DataRef&) { return 0.0; }

namespace {

template <class T>
T interp_impl(const std::vector<double>& keys, const std::vector<T>& vals, double v, T fallback) {
    const std::size_t n = std::min(keys.size(), vals.size());
    if (n == 0) return fallback;
    if (n == 1) return vals[0];
    const bool ascending = keys[n - 1] >= keys[0];
    auto before = [&](double a, double b) { return ascending ? a <= b : a >= b; };
    if (before(v, keys[0])) return vals[0];
    if (before(keys[n - 1], v)) return vals[n - 1];
    for (std::size_t i = 0; i + 1 < n; ++i) {
        if (before(keys[i], v) && before(v, keys[i + 1])) {
            const double span = keys[i + 1] - keys[i];
            const double f = span == 0 ? 0.0 : (v - keys[i]) / span;
            return vals[i] + (vals[i + 1] - vals[i]) * f;
        }
    }
    return vals[n - 1];
}

} // namespace

double interpolate(const std::vector<double>& keys, const std::vector<double>& vals, double v) {
    return interp_impl<double>(keys, vals, v, 0.0);
}

Vec3 interpolate(const std::vector<double>& keys, const std::vector<Vec3>& vals, double v) {
    return interp_impl<Vec3>(keys, vals, v, Vec3{});
}

ChainPose evaluate_chain(const Obj8& obj, int chain, const ValueFn& values) {
    ChainPose pose;
    if (chain < 0 || static_cast<std::size_t>(chain) >= obj.chains.size()) return pose;
    for (int id : obj.chains[static_cast<std::size_t>(chain)]) {
        const AnimOp& op = obj.anims[static_cast<std::size_t>(id)];
        double v = op.dataref.empty() ? 0.0 : values(op.dataref);
        if (op.loop && *op.loop > 0) v = std::fmod(v, *op.loop);
        switch (op.kind) {
        case AnimKind::Translate:
            pose.transform =
                pose.transform * Mat4::translation(interpolate(op.key_values, op.key_offsets, v));
            break;
        case AnimKind::Rotate:
            pose.transform =
                pose.transform * Mat4::rotation(op.axis, interpolate(op.key_values, op.key_angles, v));
            break;
        case AnimKind::Hide:
            if (v >= op.range_lo && v <= op.range_hi) pose.visible = false;
            break;
        case AnimKind::Show:
            if (v >= op.range_lo && v <= op.range_hi) pose.visible = true;
            break;
        }
    }
    return pose;
}

std::vector<ManipGeometry> build_manip_geometry(const Obj8& obj, const ValueFn& values,
                                                const Mat4& object_to_frame) {
    std::vector<ManipGeometry> result(obj.manips.size());
    for (std::size_t i = 0; i < result.size(); ++i) result[i].manip = static_cast<int>(i);

    std::vector<ChainPose> poses(obj.chains.size());
    std::vector<bool> evaluated(obj.chains.size(), false);

    for (const auto& b : obj.batches) {
        if (b.manip < 0 || b.lod != 0) continue;
        const auto ci = static_cast<std::size_t>(b.chain);
        if (!evaluated[ci]) {
            poses[ci] = evaluate_chain(obj, b.chain, values);
            evaluated[ci] = true;
        }
        if (!poses[ci].visible) continue;
        const Mat4 m = object_to_frame * poses[ci].transform;
        auto& g = result[static_cast<std::size_t>(b.manip)];
        g.visible = true;
        for (std::uint32_t k = b.offset; k + 2 < b.offset + b.count; k += 3) {
            g.triangles.push_back({m.transform_point(obj.vertices[obj.indices[k]]),
                                   m.transform_point(obj.vertices[obj.indices[k + 1]]),
                                   m.transform_point(obj.vertices[obj.indices[k + 2]])});
        }
    }

    for (auto& g : result) {
        if (g.triangles.empty()) continue;
        Vec3 sum;
        for (const auto& t : g.triangles) sum += t.a + t.b + t.c;
        g.bounds.center = sum / (3.0 * static_cast<double>(g.triangles.size()));
        double r2 = 0;
        for (const auto& t : g.triangles)
            for (const Vec3& p : {t.a, t.b, t.c})
                r2 = std::max(r2, dot(p - g.bounds.center, p - g.bounds.center));
        g.bounds.radius = std::sqrt(r2);
    }
    return result;
}

} // namespace vrknob
