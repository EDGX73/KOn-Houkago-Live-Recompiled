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
        System.out.println("PASS controller isolation, release, shoulders, reconnect and axes");
    }
}
