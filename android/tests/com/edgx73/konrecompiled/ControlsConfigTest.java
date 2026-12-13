package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.LinkedHashMap;
import java.util.List;
import java.util.Map;

/** PC-only parser/writer test against a Windows-style controls.ini fixture. */
public final class ControlsConfigTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    public static void main(String[] args) throws Exception {
        final Path rootPath = Files.createTempDirectory("kon-controls-test");
        final File root = rootPath.toFile();
        final File file = ControlsConfig.file(root);
        Files.createDirectories(file.getParentFile().toPath());
        Files.write(file.toPath(), ("# Windows controls example\n"
                + "[keyboard]\n"
                + "cross=K\n"
                + "circle=ENTER\n"
                + "\n"
                + "[xbox]\n"
                + "circle=B\n"
                + "cross=A\n"
                + "square=Y\n"
                + "triangle=X\n"
                + "l=RB\n"
                + "r=LB\n"
                + "start=START\n"
                + "select=BACK\n"
                + "\n"
                + "[playstation]\n"
                + "cross=CROSS\n").getBytes(StandardCharsets.UTF_8));

        final Map<String, String> parsed = ControlsConfig.readXbox(root);
        check("A".equals(parsed.get("cross")), "cross=A");
        check("B".equals(parsed.get("circle")), "circle=B");
        check("Y".equals(parsed.get("square")), "square=Y");
        check("X".equals(parsed.get("triangle")), "triangle=X");
        check("RB".equals(parsed.get("l")), "l=RB");
        check("LB".equals(parsed.get("r")), "r=LB");
        check("MENU".equals(parsed.get("start")), "start normalized");
        check("VIEW".equals(parsed.get("select")), "select normalized");

        final Map<String, String> defaults = ControlsConfig.defaults();
        check(ControlsConfig.writeXbox(root, defaults), "write");
        final Map<String, String> reread = ControlsConfig.readXbox(root);
        check("B".equals(reread.get("cross")), "defaults cross");
        final List<String> lines = Files.readAllLines(file.toPath(), StandardCharsets.UTF_8);
        check(lines.contains("# Windows controls example"), "comment preserved");
        check(lines.contains("[keyboard]"), "keyboard section preserved");
        check(lines.contains("cross=K"), "keyboard value preserved");
        check(lines.contains("[playstation]"), "playstation section preserved");
        check(lines.contains("cross=B"), "xbox cross line");
        check(lines.stream().filter(line -> line.startsWith("[xbox]")).count() == 1,
                "one xbox section");

        check(ControlsConfig.resetXbox(root), "reset");
        check(ControlsConfig.defaults().equals(ControlsConfig.readXbox(root)), "reset defaults");
        final List<String> afterReset = Files.readAllLines(file.toPath(), StandardCharsets.UTF_8);
        check(afterReset.contains("cross=K"), "keyboard survives reset");
        check(afterReset.stream().noneMatch(line -> line.startsWith("cross=A")),
                "xbox custom removed");
        System.out.println("PASS ControlsConfig: Windows fixture, defaults, write, reset");
    }
}
