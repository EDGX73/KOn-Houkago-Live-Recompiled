package com.edgx73.konrecompiled;

import static com.edgx73.konrecompiled.DiscFixture.disc;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;

/** Host test for update preferences, skipped tags and the once-per-version notes marker. */
public final class UpdatePolicyTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    public static void main(String[] args) throws Exception {
        final Path rootPath = Files.createTempDirectory("kon-update-policy");
        final File root = rootPath.toFile();

        check(UpdatePolicy.autoUpdatesEnabled(root), "updates defaults to enabled");
        check("".equals(UpdatePolicy.skippedVersion(root)), "no skipped version initially");
        UpdatePolicy.setAutoUpdatesEnabled(root, false);
        check("0".equals(GameSettings.get(root, "updates")), "updates=0 saved");
        check(!UpdatePolicy.autoUpdatesEnabled(root), "updates disabled");
        UpdatePolicy.setAutoUpdatesEnabled(root, true);
        check("1".equals(GameSettings.get(root, "updates")), "updates=1 saved");
        check(UpdatePolicy.autoUpdatesEnabled(root), "updates enabled");

        final File skipped = new File(root, UpdatePolicy.SKIPPED_FILE);
        Files.createDirectories(skipped.toPath().getParent());
        Files.write(skipped.toPath(), "# keep\nversion=0.7.0\n".getBytes(StandardCharsets.UTF_8));
        check("0.7.0".equals(UpdatePolicy.skippedVersion(root)), "read skipped version");
        UpdatePolicy.setSkippedVersion(root, "v0.8.0");
        check("v0.8.0".equals(UpdatePolicy.skippedVersion(root)), "replace skipped version");
        final String skippedText = Files.readString(skipped.toPath(), StandardCharsets.UTF_8);
        check(skippedText.contains("# keep"), "skipped file comments preserved");
        check(skippedText.split("version=").length == 2, "one skipped version line");

        // Clean tree: no notes on the first install; only the marker is saved.
        final Path cleanPath = Files.createTempDirectory("kon-update-clean");
        final File clean = cleanPath.toFile();
        check(!UpdatePolicy.hadPriorInstallation(clean), "clean tree has no prior state");
        new File(clean, "config").mkdirs();
        new File(clean, "userdata/ms0").mkdirs();
        check(!UpdatePolicy.hadPriorInstallation(clean), "empty created folders are still clean");
        check(!UpdatePolicy.shouldShowInstalledNotes(clean, "0.8.0", false),
                "clean install does not show notes");
        UpdatePolicy.markNotesSeen(clean, "0.8.0");
        check("0.8.0".equals(GameSettings.get(clean, UpdatePolicy.KEY_NOTES_SEEN)),
                "clean install saves notes_seen=version");
        check(!UpdatePolicy.shouldShowInstalledNotes(clean, "0.8.0", false),
                "notes are not repeated for the same version");
        check(UpdatePolicy.shouldShowInstalledNotes(clean, "0.9.0", false),
                "a later version shows notes once");
        check(UpdatePolicy.hadPriorInstallation(clean), "settings marker makes it prior");

        // Upgrade from 0.7.0: existing settings or game data, no notes_seen key.
        final Path priorPath = Files.createTempDirectory("kon-update-prior");
        final File prior = priorPath.toFile();
        final File settings = new File(prior, "config/settings.ini");
        Files.createDirectories(settings.toPath().getParent());
        Files.write(settings.toPath(), "language=ja\nlogic_fps=60\n".getBytes(StandardCharsets.UTF_8));
        check(UpdatePolicy.hadPriorInstallation(prior), "existing settings count as prior installation");
        check(UpdatePolicy.shouldShowInstalledNotes(prior, "0.8.0", true),
                "upgrade from 0.7.0 shows installed notes");
        UpdatePolicy.markNotesSeen(prior, "0.8.0");
        check(!UpdatePolicy.shouldShowInstalledNotes(prior, "0.8.0", true),
                "notes shown only once per version");
        check("ja".equals(GameSettings.get(prior, "language")), "other settings preserved");

        final Path discPath = Files.createTempDirectory("kon-update-disc");
        disc(discPath, GameSettings.JA);
        check(UpdatePolicy.hadPriorInstallation(discPath.toFile()), "installed ISO counts as prior state");
        final Path savePath = Files.createTempDirectory("kon-update-save");
        final File save = new File(savePath.toFile(), "userdata/ms0/SYSTEM.DAT.konpc");
        Files.createDirectories(save.toPath().getParent());
        Files.write(save.toPath(), new byte[]{1});
        check(UpdatePolicy.hadPriorInstallation(savePath.toFile()), "existing save counts as prior state");

        // Automatic vs manual prompt policy.
        check(UpdatePolicy.shouldAutoShowUpdate(true, 700, 800, "v0.8.0", "", false, false),
                "newer release shows automatically");
        check(!UpdatePolicy.shouldAutoShowUpdate(false, 700, 800, "v0.8.0", "", false, false),
                "disabled notifications do not show");
        check(!UpdatePolicy.shouldAutoShowUpdate(true, 700, 800, "v0.8.0", "", true, false),
                "already shown in this session does not repeat");
        check(!UpdatePolicy.shouldAutoShowUpdate(true, 700, 800, "v0.8.0", "v0.8.0", false, false),
                "skipped tag does not show automatically");
        check(!UpdatePolicy.shouldAutoShowUpdate(true, 700, 700, "v0.7.0", "", false, false),
                "up to date does not show");
        check(!UpdatePolicy.shouldAutoShowUpdate(true, 700, 800, "v0.8.0", "", false, true),
                "preparing/installing blocks the prompt");
        check(!UpdatePolicy.shouldAutoShowUpdate(true, 700, 800, "", "", false, false),
                "empty tag does not show");

        check(UpdatePolicy.needsGamePrepare(true, false, false), "missing module needs prepare");
        check(UpdatePolicy.needsGamePrepare(true, true, true), "stale module needs prepare");
        check(!UpdatePolicy.needsGamePrepare(true, true, false), "ready module needs no prepare");
        check(!UpdatePolicy.needsGamePrepare(false, false, true), "no ISO has no module to prepare");

        System.out.println("PASS UpdatePolicy: updates key, skipped tag, notes once, clean vs upgrade, auto policy");
    }
}
