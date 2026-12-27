// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop

#include "recorder.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <format>
#include <set>
#include <sstream>
#include <tuple>

namespace vrknob::msfs {

namespace {

constexpr double kStep = 0.01;         ///< s between polls
constexpr double kListWait = 10;       ///< s until the aircraft's list must be there
constexpr double kPollTimeout = 3;     ///< s without an answer until a value request is given up
constexpr std::size_t kPollBatch = 40; ///< value requests under way at the same time
constexpr double kQuiet = 8;           ///< s of hands off at the start
constexpr double kSettle = 0.7;        ///< s after a control was operated, for late reports
constexpr double kLookTime = 4;        ///< s to look back at the cockpit
constexpr double kHoldTime = 2;        ///< s between the two values VRKnob sends
constexpr std::size_t kMaxTries = 4;   ///< candidates tried per control
constexpr std::size_t kMaxValues = 12; ///< values kept per control for the log

std::string trim(std::string_view s) {
    const auto space = [](char c) { return std::isspace(static_cast<unsigned char>(c)) != 0; };
    while (!s.empty() && space(s.front()))
        s.remove_prefix(1);
    while (!s.empty() && space(s.back()))
        s.remove_suffix(1);
    return std::string(s);
}

std::string lower(std::string s) {
    for (char& c : s)
        c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::vector<std::string> split(std::string_view s, char at) {
    std::vector<std::string> out;
    while (true) {
        const auto end = s.find(at);
        out.push_back(trim(s.substr(0, end)));
        if (end == std::string_view::npos) return out;
        s.remove_prefix(end + 1);
    }
}

std::optional<double> to_number(const std::string& s) {
    char* end = nullptr;
    const double v = std::strtod(s.c_str(), &end);
    if (s.empty() || *end != 0 || !std::isfinite(v)) return std::nullopt;
    return v;
}

bool is_var_name(const std::string& s) {
    return s.size() > 2 && lower(s.substr(0, 2)) == "l:";
}

std::optional<RecordConfig::Step> parse_step(const std::string& text) {
    std::istringstream in(text);
    std::vector<std::string> w;
    for (std::string t; in >> t;)
        w.push_back(t);
    RecordConfig::Step s;
    if (w.size() == 2 && lower(w[0]) == "wait") {
        const auto v = to_number(w[1]);
        if (!v || *v < 0) return std::nullopt;
        s.kind = RecordConfig::Step::Kind::Wait;
        s.value = *v;
        return s;
    }
    if (w.size() != 3 && w.size() != 6) return std::nullopt;
    const auto v = to_number(w[2]);
    if (!v || (w[1] != "=" && w[1] != "+" && w[1] != "-")) return std::nullopt;
    s.kind = w[1] == "=" ? RecordConfig::Step::Kind::Set : RecordConfig::Step::Kind::Add;
    s.signal = w[0];
    s.value = w[1] == "-" ? -*v : *v;
    if (w.size() == 6) {
        const auto n = to_number(w[3].substr(1)), every = to_number(w[5]);
        if (lower(w[3].substr(0, 1)) != "x" || lower(w[4]) != "every" || !n || !every || *n < 1 ||
            *n > 1000 || *every < 0)
            return std::nullopt;
        s.times = static_cast<int>(*n);
        s.every = *every;
    }
    return s;
}

std::optional<RecordConfig::Test> parse_test(const std::string& value) {
    const std::vector<std::string> parts = split(value, '|');
    if (parts.size() != 3 || parts[0].empty()) return std::nullopt;
    RecordConfig::Test t;
    t.name = parts[0];
    for (const std::string& q : split(parts[1], '/'))
        if (!q.empty()) t.questions.push_back(q);
    for (const std::string& text : split(parts[2], ';')) {
        if (text.empty()) continue;
        const auto s = parse_step(text);
        if (!s) return std::nullopt;
        t.steps.push_back(*s);
    }
    if (t.questions.empty() || t.steps.empty()) return std::nullopt;
    return t;
}

bool same(double a, double b) {
    return a == b || std::abs(a - b) < 1e-9;
}

} // namespace

std::string number(double v) {
    char buf[40];
    std::snprintf(buf, sizeof buf, "%.6g", v);
    return buf;
}

RecordConfig parse_record_config(std::string_view text) {
    RecordConfig c;
    const auto watch = [&](const std::string& name) {
        if (std::find(c.vars.begin(), c.vars.end(), name) == c.vars.end()) c.vars.push_back(name);
    };
    if (text.starts_with("\xEF\xBB\xBF")) text.remove_prefix(3);
    int nr = 0;
    while (!text.empty()) {
        const auto end = text.find('\n');
        std::string_view raw = text.substr(0, end);
        text = end == std::string_view::npos ? std::string_view{} : text.substr(end + 1);
        ++nr;
        const std::string line = trim(raw.substr(0, raw.find('#')));
        if (line.empty()) continue;
        const auto eq = line.find('=');
        const std::string key = lower(trim(line.substr(0, eq)));
        const std::string value = eq == std::string::npos ? "" : trim(line.substr(eq + 1));
        if (key == "control" && !value.empty()) {
            const auto bar = value.find('|');
            c.controls.push_back({trim(value.substr(0, bar)),
                                  bar == std::string::npos ? "" : trim(value.substr(bar + 1))});
        } else if (key == "var" && is_var_name(value)) {
            watch(value);
        } else if (const auto test = key == "test" ? parse_test(value) : std::nullopt) {
            for (const RecordConfig::Step& s : test->steps)
                if (is_var_name(s.signal)) watch(s.signal);
            c.tests.push_back(*test);
        } else {
            c.warnings.push_back(std::format("line {} not understood: {}", nr, line));
        }
    }
    return c;
}

// ---- Recorder ----------------------------------------------------------------------------------

std::size_t Recorder::add_event(std::uint64_t hash, std::string name, bool is_text, bool listed) {
    if (const auto it = by_hash_.find(hash); it != by_hash_.end()) return it->second;
    Signal s;
    s.name = std::move(name);
    s.hash = hash;
    s.is_text = is_text;
    s.listed = listed;
    signals_.push_back(std::move(s));
    return by_hash_[hash] = signals_.size() - 1;
}

std::size_t Recorder::add_var(unsigned index, std::string name) {
    if (const auto it = by_var_.find(index); it != by_var_.end()) return it->second;
    Signal s;
    s.is_var = true;
    s.name = std::move(name);
    s.index = index;
    signals_.push_back(std::move(s));
    return by_var_[index] = signals_.size() - 1;
}

std::optional<std::size_t> Recorder::find(std::string_view name) const {
    const std::string wanted = lower(std::string(name));
    for (std::size_t i = 0; i < signals_.size(); ++i)
        if (lower(signals_[i].name) == wanted) return i;
    return std::nullopt;
}

void Recorder::clear() {
    signals_.clear();
    by_hash_.clear();
    by_var_.clear();
    active_.clear();
}

std::optional<std::size_t> Recorder::event_value(std::uint64_t hash, double value,
                                                 const std::string& text, bool is_text, bool poll) {
    auto it = by_hash_.find(hash);
    if (it == by_hash_.end()) {
        add_event(hash, std::format("(unlisted {:016x})", hash), is_text, false);
        it = by_hash_.find(hash);
    }
    signals_[it->second].is_text = is_text;
    return apply(it->second, value, text, poll);
}

std::optional<std::size_t> Recorder::var_value(unsigned index, double value) {
    const auto it = by_var_.find(index);
    if (it == by_var_.end()) return std::nullopt;
    // The first value of a variable is its state, not a change.
    return apply(it->second, value, {}, true);
}

std::optional<std::size_t> Recorder::apply(std::size_t i, double value, const std::string& text,
                                           bool poll) {
    Signal& s = signals_[i];
    const bool changed = s.known && (s.is_text ? s.text != text : !same(s.value, value));
    const bool counts = changed || !poll;
    if (counts) {
        Activity& a = active_.try_emplace(i).first->second;
        a.signal = i;
        const bool first = a.reports == 0;
        ++a.reports;
        if (changed || !s.known) ++a.changes;
        if (first) a.low = a.high = s.known ? s.value : value;
        a.has_before = a.has_before || s.known;
        a.low = std::min(a.low, value);
        a.high = std::max(a.high, value);
        a.after = value;
        a.before = value - a.low > a.high - value ? a.low : a.high;
        a.by_poll = (first || a.by_poll) && poll && !s.is_var;
        if (a.values.size() < kMaxValues) a.values.push_back(value);
    }
    s.known = true;
    s.value = value;
    s.text = text;
    return counts ? std::optional(i) : std::nullopt;
}

void Recorder::begin() {
    active_.clear();
}

void Recorder::mark_noisy() {
    for (const auto& [i, a] : active_)
        if (a.changes > 0) signals_[i].noisy = true;
}

std::vector<Activity> Recorder::candidates() const {
    std::vector<Activity> out;
    for (const auto& [i, a] : active_)
        out.push_back(a);
    std::stable_sort(out.begin(), out.end(), [&](const Activity& a, const Activity& b) {
        const auto rank = [&](const Activity& x) {
            const Signal& s = signals_[x.signal];
            return std::tuple(s.noisy, s.is_text, s.is_var, -x.changes, -x.reports);
        };
        return rank(a) < rank(b);
    });
    return out;
}

// ---- the guided test ---------------------------------------------------------------------------

namespace {

struct Result {
    std::string control;
    bool skipped = false;
    int events = 0, vars = 0; ///< quiet signals that reported something
    std::string moved_by;     ///< the one that moved the control
    bool moved_var = false;
    int tried = 0;
};

class Session {
  public:
    Session(Sim& sim, Host& host, const RecordConfig& config)
        : sim_(sim), host_(host), config_(config) {}

    int run() {
        for (const std::string& w : config_.warnings)
            host_.print("Test file: " + w);
        host_.print("Load the aircraft, sit in the cockpit with the power on, parking brake set.");
        const auto start = ask("Then press Enter here.");
        if (!start) return finish();
        host_.print("Aircraft: " + (title_.empty() ? std::string("(not reported yet)") : title_));
        if (!load()) return finish();

        if (config_.tests.empty()) {
            find_noise();
            record_all();
        } else {
            play_all();
        }
        return finish();
    }

  private:
    /// Hands off: which signals change by themselves?
    void find_noise() {
        host_.print("");
        host_.print(std::format("Don't touch anything for {} seconds: VRKnob looks at what changes "
                                "by itself ...",
                                number(kQuiet)));
        rec_.begin();
        wait(kQuiet);
        snapshot();
        rec_.mark_noisy();
        const auto quiet = rec_.candidates();
        const auto noisy = std::count_if(quiet.begin(), quiet.end(), [&](const Activity& a) {
            return rec_.signals()[a.signal].noisy;
        });
        for (const Activity& a : quiet)
            host_.log("  by itself: " + describe(a));
        host_.print(std::format("{} change by themselves; they are tried last.", noisy));
    }

    void record_all() {
        const std::size_t n = config_.controls.size();
        for (std::size_t i = 0; i < n && !stop_; ++i)
            record(config_.controls[i], std::format("Control {} of {}", i + 1, n));
        while (!stop_) {
            host_.print("");
            const auto name = ask("Another control? Type its name and press Enter, "
                                  "or just press Enter to finish.");
            if (!name || name->empty() || lower(*name) == "q") break;
            record({*name, ""}, "Extra control");
        }
    }

    /// The prepared tests of the file.
    void play_all() {
        const std::size_t n = config_.tests.size();
        for (std::size_t i = 0; i < n && !stop_; ++i) {
            const RecordConfig::Test& t = config_.tests[i];
            host_.print("");
            host_.print(std::format("=== Test {} of {}: {} ===", i + 1, n, t.name));
            play(t);
        }
        if (stop_) return;
        host_.print("");
        ask("Anything to add? Type it and press Enter, or just press Enter.");
    }

    void play(const RecordConfig::Test& t) {
        std::string& result = played_.emplace_back(t.name, "").second;
        for (const RecordConfig::Step& s : t.steps)
            if (s.kind != RecordConfig::Step::Kind::Wait && !rec_.find(s.signal)) {
                host_.print("This aircraft has no " + s.signal + "; skipped.");
                result = "skipped, no " + s.signal;
                return;
            }
        for (const std::string& q : t.questions)
            host_.print("Question afterwards: " + q);
        const auto ready = ask("Press Enter when you are ready to watch (s = skip, q = finish).");
        const std::string a = ready ? lower(*ready) : "q";
        if (a == "q") stop_ = true;
        if (a == "q" || a == "s") {
            result = "skipped";
            return;
        }
        for (bool again = true; again && !stop_;) {
            again = false;
            result.clear();
            host_.print(
                std::format("Look at the control: it starts in {} seconds.", number(kLookTime)));
            wait(kLookTime);
            run_steps(t);
            wait(kSettle);
            snapshot();
            host_.print("  done");
            for (const std::string& q : t.questions) {
                const auto answer = ask(q + " y = yes, n = no, r = show again");
                if (!answer) return;
                if (lower(*answer).starts_with("r")) {
                    again = true;
                    break;
                }
                result +=
                    (result.empty() ? "" : "; ") + q + " " + (answer->empty() ? "-" : *answer);
            }
        }
    }

    void run_steps(const RecordConfig::Test& t) {
        using Kind = RecordConfig::Step::Kind;
        // Added up here, not from MSFS's reports: those come later than quick steps.
        std::map<std::size_t, double> target;
        for (const RecordConfig::Step& s : t.steps) {
            if (s.kind == Kind::Wait) {
                wait(s.value);
                continue;
            }
            const std::size_t i = *rec_.find(s.signal);
            double& v = target.try_emplace(i, rec_.signals()[i].value).first->second;
            for (int n = 0; n < s.times && !stop_; ++n) {
                v = s.kind == Kind::Set ? s.value : v + s.value;
                const Signal& to = rec_.signals()[i];
                host_.log(std::format("  sending {} = {}", label(to), number(v)));
                if (to.is_var)
                    sim_.set_var(to.index, v);
                else
                    sim_.set_event(to.hash, v);
                wait(s.every);
            }
        }
    }

    /// Handles everything the sim sent.
    void pump() {
        msgs_.clear();
        sim_.poll(msgs_);
        for (const SimMsg& m : msgs_)
            handle(m);
    }

    void handle(const SimMsg& m) {
        using K = SimMsg::Kind;
        std::optional<std::size_t> hit;
        switch (m.kind) {
        case K::Quit:
            if (!stop_) host_.print("MSFS closed the connection.");
            stop_ = quit_ = true;
            break;
        case K::Exception:
            host_.log("SimConnect: " + m.text);
            break;
        case K::Title:
            if (loaded_ && m.text != title_)
                host_.print("The aircraft changed to \"" + m.text +
                            "\". Please close this window and start again.");
            title_ = m.text;
            break;
        case K::Listed:
            rec_.add_event(m.hash, m.text, m.is_text);
            break;
        case K::ListEnd:
            list_done_ = true;
            break;
        case K::Params:
            params_[m.hash] = m.text;
            break;
        case K::Changed:
            hit = rec_.event_value(m.hash, m.value, m.text, m.is_text, false);
            break;
        case K::Value: {
            const auto it = pending_.find(m.id);
            if (it == pending_.end()) break;
            const std::uint64_t hash = it->second;
            pending_.erase(it);
            hit = rec_.event_value(hash, m.value, m.text, m.is_text, true);
            break;
        }
        case K::Var:
            hit = rec_.var_value(m.id, m.value);
            break;
        }
        if (!hit) return;
        const Signal& s = rec_.signals()[*hit];
        const std::string text = std::format("{} = {}", label(s), shown(s));
        host_.log("    " + text + (m.kind == K::Value ? " (found by asking)" : ""));
        if (live_ && !s.noisy && announced_.insert(*hit).second)
            host_.print("    reported: " + text);
    }

    void wait(double seconds) {
        for (const double end = host_.now() + seconds; !stop_ && host_.now() < end;) {
            pump();
            host_.sleep(kStep);
        }
    }

    /// Waits for a typed line while the sim's messages keep coming in. Empty: MSFS is gone.
    std::optional<std::string> ask(const std::string& question) {
        while (host_.line()) {
        } // typed too early
        host_.print(question);
        while (!stop_) {
            pump();
            if (auto l = host_.line()) {
                host_.log("  > " + *l);
                return trim(*l);
            }
            host_.sleep(kStep);
        }
        return std::nullopt;
    }

    bool load() {
        host_.print("Reading the aircraft's input events ...");
        sim_.list_events();
        for (const double end = host_.now() + kListWait;
             !list_done_ && host_.now() < end && !stop_;) {
            pump();
            host_.sleep(kStep);
        }
        if (stop_) return false;
        loaded_ = true;
        if (!list_done_)
            host_.print("MSFS didn't answer completely; continuing with what is there.");
        sim_.subscribe_all();
        for (std::size_t i = 0; i < config_.vars.size(); ++i) {
            rec_.add_var(static_cast<unsigned>(i), config_.vars[i]);
            sim_.watch_var(static_cast<unsigned>(i), config_.vars[i]);
        }
        std::vector<std::uint64_t> hashes;
        for (const Signal& s : rec_.signals())
            if (!s.is_var) hashes.push_back(s.hash);
        // Parameters are for the log only: ask slowly, don't wait for each.
        for (std::size_t i = 0; i < hashes.size() && !stop_; ++i) {
            sim_.request_params(hashes[i]);
            if (i % kPollBatch == kPollBatch - 1) wait(0.05);
        }
        wait(0.5);
        const std::size_t unanswered = snapshot();
        host_.print(std::format("{} input events, {} variables watched.", rec_.events(),
                                config_.vars.size()));
        if (unanswered > 0)
            host_.print(std::format("{} input events didn't tell their value.", unanswered));
        for (const Signal& s : rec_.signals()) {
            const auto p = params_.find(s.hash);
            host_.log(std::format("  {} = {}{}{}", label(s), s.known ? shown(s) : "?",
                                  !s.is_var && p != params_.end() ? "  params " + p->second : "",
                                  s.is_var ? "" : std::format("  hash {}", s.hash)));
        }
        return !stop_;
    }

    /// Asks for the value of every input event; finds changes MSFS didn't report.
    /// Returns how many didn't answer.
    std::size_t snapshot() {
        std::vector<std::uint64_t> todo;
        for (const Signal& s : rec_.signals())
            if (!s.is_var && s.listed && !mute_.contains(s.hash)) todo.push_back(s.hash);
        std::size_t next = 0;
        double last = host_.now();
        std::size_t open = 0;
        while (!stop_ && (next < todo.size() || !pending_.empty())) {
            while (next < todo.size() && pending_.size() < kPollBatch) {
                pending_[++request_] = todo[next];
                sim_.request_value(todo[next++], request_);
            }
            open = pending_.size();
            pump();
            if (pending_.size() != open) last = host_.now();
            if (host_.now() - last > kPollTimeout) {
                for (const auto& [id, hash] : pending_)
                    mute_.insert(hash);
                // Nobody answered at all: this MSFS doesn't do it, so don't wait for the rest.
                if (next == mute_.size())
                    for (; next < todo.size(); ++next)
                        mute_.insert(todo[next]);
                pending_.clear();
                last = host_.now();
            }
            host_.sleep(kStep);
        }
        return mute_.size();
    }

    void record(const RecordConfig::Control& c, const std::string& heading) {
        Result r;
        r.control = c.name;
        for (bool again = true; again && !stop_;) {
            again = false;
            host_.print("");
            host_.print(std::format("=== {}: {} ===", heading, c.name));
            snapshot();
            rec_.begin();
            announced_.clear();
            live_ = true;
            host_.print(c.task.empty() ? "Operate it now, slowly." : "Now: " + c.task + ".");
            const auto answer = ask("Press Enter here when done (s = skip, q = finish).");
            const std::string a = answer ? lower(*answer) : "q";
            if (a == "q") stop_ = true;
            if (a == "q" || a == "s") {
                live_ = false;
                r.skipped = true;
                break;
            }
            wait(kSettle);
            snapshot();
            live_ = false;
            const std::vector<Activity> found = rec_.candidates();
            r.events = r.vars = 0;
            for (const Activity& x : found) {
                const Signal& s = rec_.signals()[x.signal];
                host_.log("  found: " + describe(x));
                if (!s.noisy) ++(s.is_var ? r.vars : r.events);
            }
            if (r.events + r.vars == 0) {
                host_.print("Nothing was reported for this control.");
                const auto retry = ask("Enter = next control, r = record it again.");
                again = retry && lower(*retry) == "r";
                continue;
            }
            host_.print(std::format("Found: {} input events, {} variables.", r.events, r.vars));
            try_to_move(found, r);
        }
        results_.push_back(r);
    }

    void try_to_move(const std::vector<Activity>& found, Result& r) {
        for (const Activity& x : found) {
            if (stop_ || !r.moved_by.empty() || static_cast<std::size_t>(r.tried) >= kMaxTries)
                return;
            const Signal s = rec_.signals()[x.signal];
            if (s.is_text || s.noisy) continue;
            ++r.tried;
            for (bool again = true; again && !stop_;) {
                again = false;
                host_.print(
                    std::format("Look at the control: in {} seconds VRKnob moves it with {}.",
                                number(kLookTime), label(s)));
                wait(kLookTime);
                if (x.has_before && !same(x.before, x.after)) {
                    send(s, x.before);
                    wait(kHoldTime);
                }
                send(s, x.after);
                wait(kHoldTime);
                const auto answer = ask("Did it move? y = yes, n = no, r = show again");
                const std::string a = answer ? lower(*answer) : "";
                if (a.starts_with("r")) again = true;
                if (a.starts_with("y")) {
                    r.moved_by = label(s);
                    r.moved_var = s.is_var;
                }
            }
        }
    }

    void send(const Signal& s, double value) {
        if (stop_) return;
        host_.print(std::format("  sending {} = {}", label(s), number(value)));
        if (s.is_var) {
            sim_.set_var(s.index, value);
            return;
        }
        sim_.set_event(s.hash, value);
        // What does MSFS say afterwards? Goes into the log only.
        wait(0.3);
        if (stop_ || mute_.contains(s.hash)) return;
        pending_[++request_] = s.hash;
        const unsigned id = request_;
        sim_.request_value(s.hash, id);
        wait(0.3);
        const bool answered = pending_.erase(id) == 0;
        for (const Signal& now : rec_.signals())
            if (!now.is_var && now.hash == s.hash)
                host_.log(std::format("  after sending: {}{}", shown(now),
                                      answered ? "" : " (no answer)"));
    }

    int finish() {
        host_.print("");
        host_.print("=== Result ===");
        for (const auto& [name, result] : played_)
            host_.print("  " + name + ": " + result);
        if (!config_.tests.empty()) return quit_ && played_.empty() ? 1 : 0;
        int operated = 0, seen = 0, moved = 0, by_event = 0;
        for (const Result& r : results_) {
            if (r.skipped) {
                host_.print(std::format("  {}: skipped", r.control));
                continue;
            }
            ++operated;
            if (r.events + r.vars > 0) ++seen;
            if (!r.moved_by.empty()) ++moved;
            if (!r.moved_by.empty() && !r.moved_var) ++by_event;
            host_.print(std::format("  {}: {} input events, {} variables; {}", r.control, r.events,
                                    r.vars,
                                    !r.moved_by.empty() ? "moved by " + r.moved_by
                                    : r.tried > 0       ? "not moved"
                                                        : "nothing to try"));
        }
        host_.print(std::format("{} controls operated, {} reported, {} moved by VRKnob "
                                "({} by input event, {} by variable).",
                                operated, seen, moved, by_event, moved - by_event));
        return quit_ && results_.empty() ? 1 : 0;
    }

    static std::string label(const Signal& s) { return s.is_var ? s.name : "event " + s.name; }
    static std::string shown(const Signal& s) {
        return s.is_text ? '"' + s.text + '"' : number(s.value);
    }
    std::string describe(const Activity& a) const {
        const Signal& s = rec_.signals()[a.signal];
        std::string values;
        for (double v : a.values)
            values += " " + number(v);
        return std::format("{}: {} reports, {} changes, before {}, values{}{}{}{}", label(s),
                           a.reports, a.changes, a.has_before ? number(a.before) : "?", values,
                           a.by_poll ? ", only found by asking" : "",
                           s.noisy ? ", changes by itself" : "", s.is_text ? ", text" : "");
    }

    Sim& sim_;
    Host& host_;
    const RecordConfig& config_;
    Recorder rec_;
    std::vector<SimMsg> msgs_;
    std::string title_;
    std::map<std::uint64_t, std::string> params_;
    std::map<unsigned, std::uint64_t> pending_; ///< value requests under way: id -> hash
    std::set<std::uint64_t> mute_;              ///< events that never tell their value
    std::set<std::size_t> announced_;
    std::vector<Result> results_;
    std::vector<std::pair<std::string, std::string>> played_; ///< prepared test -> answers
    unsigned request_ = 0;
    bool list_done_ = false, loaded_ = false, live_ = false, stop_ = false, quit_ = false;
};

} // namespace

int run_recording(Sim& sim, Host& host, const RecordConfig& config) {
    return Session(sim, host, config).run();
}

} // namespace vrknob::msfs
