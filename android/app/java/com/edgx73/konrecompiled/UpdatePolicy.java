package com.edgx73.konrecompiled;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.util.ArrayList;
import java.util.List;

/**
 * Pure update and "what's new" policy shared by the launcher and host tests.
 *
 * <p>config/settings.ini: {@code updates=0|1} means notify/check on open (same
 * meaning as the Windows launcher, default 1); {@code notes_seen=X.Y.Z} is the
 * last version whose release notes were shown. The skipped release tag lives
 * in config/actualizacion_omitida.txt (version=TAG), also shared with Windows.
 */
final class UpdatePolicy {
    static final String KEY_UPDATES = "updates";
    static final String KEY_NOTES_SEEN = "notes_seen";
    static final String SKIPPED_FILE = "config/actualizacion_omitida.txt";
    static final String SKIPPED_KEY = "version";

    private UpdatePolicy() {
    }

    static boolean autoUpdatesEnabled(File root) {
        final String value = GameSettings.get(root, KEY_UPDATES);
        return value == null || !"0".equals(value.trim());
    }

    static void setAutoUpdatesEnabled(File root, boolean enabled) throws IOException {
        GameSettings.set(root, KEY_UPDATES, enabled ? "1" : "0");
    }

    static String skippedVersion(File root) {
        final String value = readKey(new File(root, SKIPPED_FILE), SKIPPED_KEY);
        return value == null ? "" : value.trim();
    }

    static void setSkippedVersion(File root, String tag) throws IOException {
        if (tag == null || tag.trim().isEmpty() || tag.indexOf('\n') >= 0 || tag.indexOf('\r') >= 0) {
            return;
        }
        writeKey(new File(root, SKIPPED_FILE), SKIPPED_KEY, tag.trim());
    }

    /**
     * True when there was already an installation, settings or saves before
     * this first launch of the new version (upgrade from 0.7.0 -> show notes).
     * An empty tree from a clean install has no files yet.
     */
    static boolean hadPriorInstallation(File root) {
        if (root == null) {
            return false;
        }
        if (!GameSettings.installedLanguages(root).isEmpty()) {
            return true;
        }
        return anyRegularFile(new File(root, "config"), 2)
                || anyRegularFile(new File(root, "userdata"), 2)
                || anyRegularFile(new File(root, "modules"), 1)
                || anyRegularFile(new File(root, "analysis"), 2)
                || anyRegularFile(new File(root, "recomp_cache"), 2);
    }

    private static boolean anyRegularFile(File directory, int depth) {
        if (directory == null || depth < 0) {
            return false;
        }
        final Path path = directory.toPath();
        if (Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS)) {
            return true;
        }
        if (!Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS) || depth == 0) {
            return false;
        }
        try (java.nio.file.DirectoryStream<Path> entries = Files.newDirectoryStream(path)) {
            for (Path child : entries) {
                if (Files.isRegularFile(child, LinkOption.NOFOLLOW_LINKS)) {
                    return true;
                }
                if (Files.isDirectory(child, LinkOption.NOFOLLOW_LINKS)
                        && anyRegularFile(child.toFile(), depth - 1)) {
                    return true;
                }
            }
        } catch (IOException ignored) {
        }
        return false;
    }

    /**
     * Whether to show the installed version's notes. A later version than the
     * saved one always shows; with no key at all it shows only when previous
     * settings or game data existed (upgrade), not on a clean install.
     */
    static boolean shouldShowInstalledNotes(File root, String version, boolean hadPriorState) {
        if (version == null || version.trim().isEmpty()) {
            return false;
        }
        final String seen = GameSettings.get(root, KEY_NOTES_SEEN);
        if (version.equals(seen)) {
            return false;
        }
        if (seen != null && !seen.trim().isEmpty()) {
            return true;
        }
        return hadPriorState;
    }

    static void markNotesSeen(File root, String version) throws IOException {
        if (version == null || version.trim().isEmpty()) {
            return;
        }
        GameSettings.set(root, KEY_NOTES_SEEN, version.trim());
    }

    /**
     * Automatic prompt decision at launcher open. Later in the same session,
     * a skipped tag, disabled notifications, an already shown tag and any
     * preparation/installation block the prompt. Manual checks use their own
     * path and ignore skipped versions.
     */
    static boolean shouldAutoShowUpdate(boolean autoEnabled, int installedVersionCode,
                                        int newVersionCode, String tag, String skippedTag,
                                        boolean shownThisSession, boolean blocked) {
        if (!autoEnabled || blocked || shownThisSession) {
            return false;
        }
        if (newVersionCode <= installedVersionCode) {
            return false;
        }
        if (tag == null || tag.trim().isEmpty()) {
            return false;
        }
        return !tag.equals(skippedTag);
    }

    static boolean needsGamePrepare(boolean isoInstalled, boolean moduleInstalled,
                                    boolean moduleProblem) {
        return isoInstalled && (!moduleInstalled || moduleProblem);
    }

    private static String readKey(File file, String key) {
        if (file == null || !file.isFile()) {
            return null;
        }
        try {
            for (String line : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
                if (line.startsWith(key + "=")) {
                    return line.substring(key.length() + 1);
                }
            }
        } catch (IOException ignored) {
        }
        return null;
    }

    private static void writeKey(File file, String key, String value) throws IOException {
        final Path target = file.toPath();
        final Path parent = target.getParent();
        if (parent != null && !Files.isDirectory(parent)) {
            Files.createDirectories(parent);
        }
        final List<String> lines = new ArrayList<>();
        boolean replaced = false;
        if (Files.isRegularFile(target)) {
            for (String line : Files.readAllLines(target, StandardCharsets.UTF_8)) {
                if (line.startsWith(key + "=")) {
                    if (!replaced) {
                        lines.add(key + "=" + value);
                        replaced = true;
                    }
                } else {
                    lines.add(line);
                }
            }
        }
        if (!replaced) {
            lines.add(key + "=" + value);
        }
        final Path temporary = target.resolveSibling(target.getFileName() + ".tmp");
        Files.write(temporary, lines, StandardCharsets.UTF_8);
        try {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING,
                    StandardCopyOption.ATOMIC_MOVE);
        } catch (java.nio.file.AtomicMoveNotSupportedException unsupported) {
            Files.move(temporary, target, StandardCopyOption.REPLACE_EXISTING);
        }
    }
}
