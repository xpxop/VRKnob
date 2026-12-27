// SPDX-License-Identifier: MIT
// Copyright (c) 2026 xpxop
// MSFS 2024 recording test (project_plan.md §8 M4b T2): which controls does MSFS report when the
// pilot operates them, and can they be moved from outside? This part knows neither SimConnect nor
// Windows, so tests run it against a simulated sim.
#pragma once

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vrknob::msfs {

/// What the program asks from the sim. Answers arrive as SimMsg from poll().
struct SimMsg {
    enum class Kind {
        Quit,      ///< MSFS closed the connection
        Exception, ///< text = what failed
        Title,     ///< text = aircraft title
        Listed,    ///< one input event of the aircraft: hash, text = name, is_text
        ListEnd,   ///< the list is complete
        Params,    ///< hash, text = parameter list
        Changed,   ///< subscription: hash, value (or text)
        Value,     ///< answer to request_value: id, value (or text)
        Var,       ///< watched variable: id = its index, value
    };
    Kind kind{};
    std::uint64_t hash = 0;
    unsigned id = 0;
    double value = 0;
    std::string text;
    bool is_text = false;
};

class Sim {
  public:
    virtual ~Sim() = default;
    virtual void list_events() = 0;
    virtual void subscribe_all() = 0;
    virtual void request_params(std::uint64_t hash) = 0;
    virtual void request_value(std::uint64_t hash, unsigned id) = 0;
    virtual void set_event(std::uint64_t hash, double value) = 0;
    virtual void watch_var(unsigned index, const std::string& name) = 0;
    virtual void set_var(unsigned index, double value) = 0;
    virtual void poll(std::vector<SimMsg>& out) = 0;
};

/// Console, clock and log file.
class Host {
  public:
    virtual ~Host() = default;
    virtual double now() = 0; ///< seconds, steady
    virtual void sleep(double seconds) = 0;
    /// The next line typed, without waiting; empty optional = nothing typed yet.
    virtual std::optional<std::string> line() = 0;
    virtual void print(const std::string& text) = 0; ///< screen and log
    virtual void log(const std::string& text) = 0;   ///< log only
};

/// The test's text file, '#' starts a comment:
///   control = <name> | <what to do>               record what the pilot does, then play it back
///   test = <name> | <question> / <question> | <step>; <step> ...      play prepared steps
///   var = L:<name>                                a variable to watch
/// Steps: "wait <seconds>", "<signal> = <value>", "<signal> + <n>" or "- <n>" (from its value),
/// the last three also with " x<times> every <seconds>". Signal: L:<name> or an input event's name.
struct RecordConfig {
    struct Control {
        std::string name, task;
    };
    struct Step {
        enum class Kind { Wait, Set, Add };
        Kind kind{};
        std::string signal;
        double value = 0; ///< seconds for Wait
        int times = 1;
        double every = 0;
    };
    struct Test {
        std::string name;
        std::vector<std::string> questions;
        std::vector<Step> steps;
    };
    std::vector<Control> controls;
    std::vector<Test> tests;
    std::vector<std::string> vars;
    std::vector<std::string> warnings;
};
RecordConfig parse_record_config(std::string_view text);

/// One thing that can change: an input event or a watched variable.
struct Signal {
    bool is_var = false;
    std::string name;
    std::uint64_t hash = 0; ///< input events
    unsigned index = 0;     ///< variables
    bool listed = true;     ///< false: reported, but not in the aircraft's list
    bool is_text = false;
    bool known = false; ///< `value` holds something
    double value = 0;
    std::string text;
    bool noisy = false; ///< changed while nobody touched anything
};

/// What a signal did while one control was operated.
struct Activity {
    std::size_t signal = 0;
    int reports = 0;         ///< notifications, also with an unchanged value
    int changes = 0;         ///< of these with a new value
    bool by_poll = false;    ///< found only by comparing before and after
    bool has_before = false; ///< `before` is known
    double before = 0;       ///< the value seen that is furthest from `after`
    double after = 0;        ///< the last value
    double low = 0, high = 0;
    std::vector<double> values; ///< the first few new values
};

/// Keeps the signals and attributes their changes to the control being operated.
class Recorder {
  public:
    std::size_t add_event(std::uint64_t hash, std::string name, bool is_text, bool listed = true);
    std::size_t add_var(unsigned index, std::string name);
    void clear();

    /// A value arrived. `poll`: from an explicit request, not a notification.
    /// Returns the signal if this counts as activity (a notification or a new value).
    std::optional<std::size_t> event_value(std::uint64_t hash, double value,
                                           const std::string& text, bool is_text, bool poll);
    std::optional<std::size_t> var_value(unsigned index, double value);

    void begin();      ///< start of a window: forget the activity
    void mark_noisy(); ///< everything active in this window changes by itself
    /// Active signals, the most likely first: quiet before noisy, input events before variables,
    /// movable before text, then the most changes.
    std::vector<Activity> candidates() const;

    /// By name: "L:<name>" or an input event (not case-sensitive).
    std::optional<std::size_t> find(std::string_view name) const;
    const std::vector<Signal>& signals() const { return signals_; }
    std::size_t events() const { return by_hash_.size(); }

  private:
    std::optional<std::size_t> apply(std::size_t i, double value, const std::string& text,
                                     bool poll);
    std::vector<Signal> signals_;
    std::map<std::uint64_t, std::size_t> by_hash_;
    std::map<unsigned, std::size_t> by_var_;
    std::map<std::size_t, Activity> active_;
};

/// The guided test. Returns the exit code.
int run_recording(Sim& sim, Host& host, const RecordConfig& config);

std::string number(double v);

} // namespace vrknob::msfs
