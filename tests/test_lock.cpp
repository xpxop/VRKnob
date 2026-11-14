#include "vrknob/lock.h"

#include <doctest/doctest.h>

using namespace vrknob;

TEST_CASE("lock, always-on mode: first input locks the focus, timeout releases") {
    Settings s; // timeout 1.5 s
    LockStateMachine m(s);
    CHECK(m.input(0.0, -1, -1, false) == -1); // nothing in focus: ignored
    CHECK_FALSE(m.locked());

    CHECK(m.input(1.0, 7, 2, false) == 7);
    CHECK(m.locked());
    CHECK(m.gazed_part() == 2);
    // Looking elsewhere does not matter while locked; each input restarts the timeout.
    CHECK(m.input(2.0, 3, 0, false) == 7);
    CHECK_FALSE(m.tick(3.4));
    CHECK(m.remaining(3.4) == doctest::Approx(0.1));
    CHECK(m.tick(3.5));
    CHECK_FALSE(m.locked());
    CHECK(m.input(4.0, 3, 0, false) == 3); // new lock on the new focus
}

TEST_CASE("lock: a held push keeps the lock alive") {
    Settings s;
    LockStateMachine m(s);
    CHECK(m.input(0.0, 5, -1, false) == 5);
    m.push_held(0.0, true);
    CHECK_FALSE(m.tick(10.0));
    m.push_held(10.0, false);
    CHECK_FALSE(m.tick(11.0));
    CHECK(m.tick(11.5));
}

TEST_CASE("lock, push-to-lock mode") {
    Settings s;
    s.mode = TargetingMode::PushToLock;
    LockStateMachine m(s);
    CHECK(m.input(0.0, 4, -1, false) == -1); // not holding, no lock: ignored

    m.hold_pressed();
    CHECK(m.hold_released(1.0, 4, 1));
    CHECK(m.control() == 4);
    CHECK(m.input(2.0, 9, -1, false) == 4); // gaze elsewhere: still the locked control
    CHECK(m.tick(3.5));

    // Input while holding locks the current focus immediately and follows it.
    m.hold_pressed();
    CHECK(m.input(4.0, 6, -1, true) == 6);
    CHECK(m.input(4.1, 8, -1, true) == 8);
    CHECK_FALSE(m.hold_released(4.2, -1, -1)); // released over nothing: keeps 8
    CHECK(m.control() == 8);

    // Pressing hold again drops the lock.
    m.hold_pressed();
    CHECK_FALSE(m.locked());
}

TEST_CASE("lock: disabled ignores input and drops a lock") {
    Settings s;
    LockStateMachine m(s);
    CHECK(m.input(0.0, 2, -1, false) == 2);
    s.enabled = false;
    CHECK(m.input(0.1, 2, -1, false) == -1);
    CHECK(m.tick(0.2));
    CHECK_FALSE(m.locked());
}
