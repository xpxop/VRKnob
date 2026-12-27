// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// The MSFS recording test (msfs/src/recorder.h) against a simulated sim and console.

#include "recorder.h"

#include <doctest/doctest.h>

#include <deque>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <string>
#include <vector>

using namespace vrknob::msfs;

namespace {

SimMsg msg(SimMsg::Kind kind, std::uint64_t hash, double value, std::string text = {}) {
    SimMsg m;
    m.kind = kind;
    m.hash = hash;
    m.value = value;
    m.text = std::move(text);
    return m;
}

struct FakeSim : Sim {
    struct Event {
        std::string name;
        double value = 0;
        bool reports = true; ///< the subscription tells about changes
        bool answers = true; ///< GetInputEvent works
    };
    std::map<std::uint64_t, Event> events;
    std::vector<std::string> var_names;
    std::map<std::string, double> vars; ///< the ones that exist
    std::vector<SimMsg> queue;
    std::vector<std::string> sets; ///< what VRKnob sent
    int requests = 0;
    bool subscribed = false;

    void change(std::uint64_t hash, double v) {
        events[hash].value = v;
        if (subscribed && events[hash].reports)
            queue.push_back(msg(SimMsg::Kind::Changed, hash, v));
    }
    void change_var(const std::string& name, double v) {
        vars[name] = v;
        for (std::size_t i = 0; i < var_names.size(); ++i)
            if (var_names[i] == name) {
                SimMsg m = msg(SimMsg::Kind::Var, 0, v);
                m.id = static_cast<unsigned>(i);
                queue.push_back(m);
            }
    }

    void list_events() override {
        for (const auto& [h, e] : events)
            queue.push_back(msg(SimMsg::Kind::Listed, h, 0, e.name));
        queue.push_back(msg(SimMsg::Kind::ListEnd, 0, 0));
    }
    void subscribe_all() override { subscribed = true; }
    void request_params(std::uint64_t hash) override {
        queue.push_back(msg(SimMsg::Kind::Params, hash, 0, ";FLOAT64"));
    }
    void request_value(std::uint64_t hash, unsigned id) override {
        ++requests;
        if (!events[hash].answers) return;
        SimMsg m = msg(SimMsg::Kind::Value, 0, events[hash].value);
        m.id = id;
        queue.push_back(m);
    }
    void set_event(std::uint64_t hash, double v) override {
        sets.push_back(events[hash].name + "=" + number(v));
        change(hash, v);
    }
    void watch_var(unsigned index, const std::string& name) override {
        if (var_names.size() <= index) var_names.resize(index + 1);
        var_names[index] = name;
        change_var(name, vars.contains(name) ? vars[name] : 0);
    }
    void set_var(unsigned index, double v) override {
        sets.push_back(var_names[index] + "=" + number(v));
        change_var(var_names[index], v);
    }
    void poll(std::vector<SimMsg>& out) override {
        out.insert(out.end(), queue.begin(), queue.end());
        queue.clear();
    }
};

/// Answers each question after half a second; an answer can operate controls first.
struct FakeHost : Host {
    struct Answer {
        std::string question; ///< must be part of the question
        std::string line;
        std::function<void()> before;
    };
    std::deque<Answer> script;
    std::function<void(double)> tick;
    std::string screen, logged;
    double t = 0, ready = -1;

    double now() override { return t; }
    void sleep(double s) override {
        t += s;
        if (tick) tick(t);
        REQUIRE(t < 3600); // a wait that never ends
    }
    std::optional<std::string> line() override {
        if (ready < 0 || t < ready) return std::nullopt;
        ready = -1;
        const Answer a = script.front();
        script.pop_front();
        return a.line;
    }
    void print(const std::string& text) override {
        screen += text + "\n";
        log(text);
        if (!script.empty() && text.find(script.front().question) != std::string::npos) {
            ready = t + 0.5;
            if (script.front().before) script.front().before();
        }
    }
    void log(const std::string& text) override { logged += text + "\n"; }
    bool shows(const std::string& s) const { return screen.find(s) != std::string::npos; }
};

} // namespace

TEST_CASE("msfs recorder: config file") {
    const RecordConfig c = parse_record_config("\xEF\xBB\xBF# comment\r\n"
                                               "control = Speed knob | turn it # 3 clicks\r\n"
                                               "Control=Bare name\r\n"
                                               "var = L:E_FCU_SPEED\r\n"
                                               "var = L:E_FCU_SPEED\r\n"
                                               "var = SPEED\r\n"
                                               "nonsense");
    REQUIRE(c.controls.size() == 2);
    CHECK(c.controls[0].name == "Speed knob");
    CHECK(c.controls[0].task == "turn it");
    CHECK(c.controls[1].name == "Bare name");
    CHECK(c.controls[1].task.empty());
    CHECK(c.vars == std::vector<std::string>{"L:E_FCU_SPEED"});
    CHECK(c.warnings.size() == 2);
}

TEST_CASE("msfs recorder: changes, first values and order of the candidates") {
    Recorder r;
    const auto a = r.add_event(1, "A", false), b = r.add_event(2, "B", false);
    const auto v = r.add_var(0, "L:V");
    CHECK(r.add_event(1, "again", false) == a);
    r.begin();
    CHECK_FALSE(r.event_value(1, 5, "", false, true)); // first value, asked for
    CHECK_FALSE(r.event_value(1, 5, "", false, true));
    CHECK_FALSE(r.var_value(0, 2)); // a variable's first value is its state
    CHECK(r.candidates().empty());

    r.event_value(1, 6, "", false, false);
    r.event_value(1, 8, "", false, false);
    r.event_value(1, 7, "", false, false);
    r.event_value(2, 1, "", false, false);
    r.event_value(2, 1, "", false, false); // reported again, same value
    r.var_value(0, 3);
    auto c = r.candidates();
    REQUIRE(c.size() == 3);
    CHECK(c[0].signal == a);
    CHECK(c[0].changes == 3);
    CHECK(c[0].before == 5); // furthest from the last value
    CHECK(c[0].after == 7);
    CHECK(c[1].signal == b);
    CHECK(c[1].reports == 2);
    CHECK(c[1].changes == 1);
    CHECK(c[1].has_before); // known since the first report
    CHECK(c[2].signal == v);

    r.mark_noisy();
    r.begin();
    CHECK(r.candidates().empty());
    r.event_value(99, 1, "", false, false); // not in the list
    r.event_value(1, 9, "", false, true);   // found by asking
    c = r.candidates();
    REQUIRE(c.size() == 2);
    CHECK_FALSE(r.signals()[c[0].signal].listed);
    CHECK(c[1].by_poll);
}

TEST_CASE("msfs recorder: guided test, moved by input event, by variable and not reported") {
    FakeSim sim;
    sim.events[10] = {"KNOB", 3};
    sim.events[11] = {"SILENT", 0, false}; // changes, but the subscription doesn't tell
    sim.events[12] = {"CLOCK", 0};
    sim.vars["L:E_KNOB"] = 100;
    FakeHost host;
    double clock = 0;
    host.tick = [&](double t) {
        if (t >= clock + 1) sim.change(12, clock = t); // changes by itself all the time
    };
    const RecordConfig config = parse_record_config("control = Knob | turn it\ncontrol = Silent\n"
                                                    "control = Var knob\ncontrol = Dead\n"
                                                    "var = L:E_KNOB\nvar = L:MISSING\n");
    host.script = {
        {"Then press Enter", "", {}},
        {"Press Enter here when done", "",
         [&] { sim.change(10, 4), sim.change(10, 6), sim.change(10, 5); }},
        {"Did it move?", "r", {}},
        {"Did it move?", "Y", {}},
        {"Press Enter here when done", "", [&] { sim.change(11, 1); }},
        {"Did it move?", "n", {}},
        {"Press Enter here when done", "", [&] { sim.change_var("L:E_KNOB", 101); }},
        {"Did it move?", "y", {}},
        {"Press Enter here when done", "", {}},
        {"Enter = next control", "", {}},
        {"Another control?", "", {}},
    };
    CHECK(run_recording(sim, host, config) == 0);
    INFO(host.logged);
    CHECK(host.script.empty());
    CHECK(sim.sets == std::vector<std::string>{"KNOB=3", "KNOB=5", "KNOB=3", "KNOB=5", "SILENT=0",
                                               "SILENT=1", "L:E_KNOB=100", "L:E_KNOB=101"});
    CHECK(host.shows("1 change by themselves"));
    CHECK(host.shows("Knob: 1 input events, 0 variables; moved by event KNOB"));
    CHECK(host.shows("Silent: 1 input events, 0 variables; not moved"));
    CHECK(host.shows("Var knob: 0 input events, 1 variables; moved by L:E_KNOB"));
    CHECK(host.shows("Dead: 0 input events, 0 variables; nothing to try"));
    CHECK(host.shows(
        "4 controls operated, 3 reported, 2 moved by VRKnob (1 by input event, 1 by variable)."));
}

TEST_CASE("msfs recorder: value requests without an answer don't hold up the test") {
    FakeSim sim;
    for (std::uint64_t i = 1; i <= 1000; ++i)
        sim.events[i] = {"E" + std::to_string(i), 0, true, false};
    FakeHost host;
    host.script = {{"Then press Enter", "", {}},
                   {"Press Enter here when done", "", [&] { sim.change(5, 1); }},
                   {"Did it move?", "y", {}},
                   {"Another control?", "", {}}};
    CHECK(run_recording(sim, host, parse_record_config("control = Knob")) == 0);
    CHECK(sim.requests == 40); // one batch, then given up
    CHECK(host.t < 40);
    CHECK(host.shows("1000 input events didn't tell their value."));
    CHECK(host.shows("moved by event E5"));
}

TEST_CASE("msfs recorder: skip, finish early and MSFS closing") {
    FakeSim sim;
    sim.events[1] = {"A", 0};
    const RecordConfig config =
        parse_record_config("control = One\ncontrol = Two\ncontrol = Three");
    SUBCASE("skip and finish") {
        FakeHost host;
        host.script = {{"Then press Enter", "", {}},
                       {"Press Enter here when done", "s", {}},
                       {"Press Enter here when done", "q", {}}};
        CHECK(run_recording(sim, host, config) == 0);
        CHECK(host.shows("One: skipped"));
        CHECK_FALSE(host.shows("Three"));
        CHECK(host.shows("0 controls operated"));
    }
    SUBCASE("MSFS closes") {
        FakeHost host;
        host.script = {{"Then press Enter", "", {}},
                       {"Press Enter here when done", "",
                        [&] { sim.queue.push_back(msg(SimMsg::Kind::Quit, 0, 0)); }}};
        run_recording(sim, host, config);
        CHECK(host.shows("MSFS closed the connection."));
        CHECK(host.shows("=== Result ==="));
    }
}

TEST_CASE("msfs recorder: prepared steps are read") {
    const RecordConfig c = parse_record_config(
        "test = Knob | Moved? / Turned? | L:A + 2; wait 0.5; EVENT = -1 x10 every 0.05; L:A - 1\n"
        "test = No steps | Moved? |\n"
        "test = Bad step | Moved? | L:A * 2\n"
        "test = Bad count | Moved? | L:A + 1 y10 every 1\n"
        "test = Two parts only | L:A + 1\n");
    REQUIRE(c.tests.size() == 1);
    CHECK(c.warnings.size() == 4);
    const RecordConfig::Test& t = c.tests[0];
    CHECK(t.questions == std::vector<std::string>{"Moved?", "Turned?"});
    REQUIRE(t.steps.size() == 4);
    CHECK(t.steps[0].kind == RecordConfig::Step::Kind::Add);
    CHECK(t.steps[1].kind == RecordConfig::Step::Kind::Wait);
    CHECK(t.steps[2].kind == RecordConfig::Step::Kind::Set);
    CHECK(t.steps[2].value == -1);
    CHECK(t.steps[2].times == 10);
    CHECK(t.steps[2].every == doctest::Approx(0.05));
    CHECK(t.steps[3].value == -1);
    CHECK(c.vars == std::vector<std::string>{"L:A"}); // watched without an own line
}

TEST_CASE("msfs recorder: the shipped test files have no mistakes") {
    for (const char* name : {"VRKnob_record.txt", "VRKnob_followup.txt"}) {
        CAPTURE(name);
        std::ifstream in(std::string(VRKNOB_MSFS_FILES_DIR "/") + name, std::ios::binary);
        REQUIRE(in);
        const RecordConfig c = parse_record_config(
            std::string{std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()});
        CHECK(c.warnings.empty());
        CHECK(c.controls.size() + c.tests.size() >= 8);
    }
}

TEST_CASE("msfs recorder: prepared steps are played") {
    FakeSim sim;
    sim.events[10] = {"KNOB", 0};
    sim.vars["L:BUTTON"] = 4;
    FakeHost host;
    const RecordConfig config =
        parse_record_config("test = Button | Pressed? | L:BUTTON + 1; wait 0.1; L:BUTTON + 1\n"
                            "test = Gone | Moved? | MISSING = 1\n"
                            "test = Knob | Changed? / Turned? | knob = 1 x3 every 0.05\n"
                            "test = Later | Moved? | KNOB = 1\n");
    host.script = {{"Then press Enter", "", {}},
                   {"Press Enter when you are ready", "", {}},
                   {"Pressed? y = yes", "r", {}},
                   {"Pressed? y = yes", "y", {}},
                   {"Press Enter when you are ready", "", {}},
                   {"Changed? y = yes", "y", {}},
                   {"Turned? y = yes", "n", {}},
                   {"Press Enter when you are ready", "s", {}},
                   {"Anything to add?", "all good", {}}};
    CHECK(run_recording(sim, host, config) == 0);
    INFO(host.logged);
    CHECK(host.script.empty());
    CHECK(sim.sets == std::vector<std::string>{"L:BUTTON=5", "L:BUTTON=6", "L:BUTTON=7",
                                               "L:BUTTON=8", "KNOB=1", "KNOB=1", "KNOB=1"});
    CHECK(host.shows("Button: Pressed? y"));
    CHECK(host.shows("Gone: skipped, no MISSING"));
    CHECK(host.shows("Knob: Changed? y; Turned? n"));
    CHECK(host.shows("Later: skipped"));
    CHECK(host.logged.find("> all good") != std::string::npos);
    CHECK_FALSE(host.shows("Don't touch anything")); // nothing to record
}
