package com.edgx73.konrecompiled;

/** PC-only geometry regression suite. No device or Android framework needed. */
public final class TouchLayoutTest {
    private static void check(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    public static void main(String[] args) {
        TouchLayout p = new TouchLayout();
        int count = 0;
        for (int[] screen : new int[][]{{3120,1440},{1920,1080},{1280,800},{1024,768},{780,360}}) {
            for (int size = 80; size <= 115; size++) {
                float previous = 0;
                for (int height = 0; height <= 100; height++) {
                    p.resize(screen[0], screen[1], size, height);
                    check(p.centerY > previous, "position slider");
                    previous = p.centerY;
                    check(p.hit(p.padX,p.centerY) == 0, "neutral centre");
                    check(p.hit(p.padX-p.gap,p.centerY-p.gap) == 0x90, "diagonal");
                    check(p.hit(p.padX,p.centerY+p.gap) == 0x40, "down");
                    check(p.hit(p.edgeX,p.shoulderY) == 0x100, "left shoulder");
                    check(p.hit(p.width-p.edgeX,p.shoulderY) == 0x200, "right shoulder");
                    check(p.hit(p.edgeX,p.systemY) == 1, "select");
                    check(p.hit(p.width-p.edgeX,p.systemY) == 8, "start");
                    for (int i = 0; i < 4; i++) {
                        check(p.x[i]+p.radius < p.width && p.y[i]-p.radius > 0
                                && p.y[i]+p.radius < screen[1], "on screen");
                        for (int j = 0; j < 16; j++) {
                            double angle = Math.PI*j/8;
                            float x = p.x[i] + (float)Math.cos(angle)*p.radius;
                            float y = p.y[i] + (float)Math.sin(angle)*p.radius;
                            check(p.hit(x,y) == TouchLayout.FACE[i], "overlapping face target");
                        }
                    }
                    count++;
                }
            }
        }
        System.out.println("PASS TouchLayout: " + count + " configurations");
    }
}
