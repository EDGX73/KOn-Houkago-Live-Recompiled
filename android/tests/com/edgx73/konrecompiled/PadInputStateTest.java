package com.edgx73.konrecompiled;

public final class PadInputStateTest {
    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    public static void main(String[] args) {
        PadInputState first = new PadInputState(), second = new PadInputState();
        first.key(1, 0x2000, true);
        first.motion(1, -1, -1, 0);
        check(second.buttons() == 0 && second.x() == 128, "independent controllers");
        check(first.buttons() == 0x2080 && first.x() == 255 && first.y() == 1, "keys and axes");
        first.key(1, 0x2000, false);
        first.motion(0.1f, 0, 0, 0);
        check(first.buttons() == 0 && first.x() == 128, "release and dead zone");
        first.key(2, 0x100, true);
        first.key(3, 0x100, true);
        first.key(2, 0x100, false);
        check(first.buttons() == 0x100, "one shoulder trigger remains held");
        first = new PadInputState(); // removal/reconnect creates a clean state
        check(first.buttons() == 0 && first.x() == 128 && first.y() == 128, "reconnect neutral");
        first.motion(Float.NaN, Float.POSITIVE_INFINITY, 0, 0);
        check(first.x() == 128 && first.y() == 128, "invalid axes neutral");
        check(first.changed(0, 128, 128, false), "first neutral report");
        check(!first.changed(0, 128, 128, false), "duplicate neutral report");
        check(first.changed(0x10, 128, 128, false), "keyboard direction");
        check(!first.changed(0x10, 128, 128, false), "repeated key-down");
        check(first.changed(0x10, 128, 128, true), "controller mode change");
        check(first.changed(0x10, 129, 128, true), "stick moved");
        check(first.changed(0, 129, 128, true), "short release");
        check(first.changed(0x10, 129, 128, true), "second press after release");
        check(second.changed(0x10, 129, 128, true), "other device still reports");
        System.out.println("PASS controller isolation, release, shoulders, reconnect and axes");
    }
}
