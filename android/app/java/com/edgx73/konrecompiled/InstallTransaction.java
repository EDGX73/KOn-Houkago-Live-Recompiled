package com.edgx73.konrecompiled;

import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;

/**
 * Stages related files on the destination volume. Only callers' fixed paths
 * participate. An interrupted swap is rolled back on the next launch.
 * Callers serialize access to each workspace.
 */
final class InstallTransaction implements AutoCloseable {
    private final Path root;
    private final Path work;
    private final String[] targets;

    InstallTransaction(File root, String workspace, String... targets) throws IOException {
        this.root = root.toPath();
        this.work = this.root.resolve(workspace);
        this.targets = targets.clone();
        recover();
    }

    Path staging() throws IOException {
        if (Files.notExists(work, LinkOption.NOFOLLOW_LINKS)) {
            Files.createDirectories(root);
            Files.createDirectory(work);
            Files.createFile(work.resolve("kon-transaction"));
        }
        return Files.createDirectories(work.resolve("new"));
    }

    // A missing staged item is left alone unless explicitly listed for removal.
    void commit(String... remove) throws IOException {
        Path incoming = staging();
        for (String name : targets) {
            Path next = incoming.resolve(name);
            boolean missing = Files.notExists(next, LinkOption.NOFOLLOW_LINKS);
            if (missing && !java.util.Arrays.asList(remove).contains(name)) continue;
            Path current = root.resolve(name);
            Path old = work.resolve("old").resolve(name);
            Files.createDirectories(current.getParent());
            if (!Files.notExists(current, LinkOption.NOFOLLOW_LINKS)) {
                Files.createDirectories(old.getParent());
                Files.move(current, old);
            } else {
                Path absent = work.resolve("absent").resolve(name);
                Files.createDirectories(absent.getParent());
                Files.createFile(absent);
            }
            if (!missing) Files.move(next, current);
        }
        Files.createFile(work.resolve("committed"));
    }

    private void recover() throws IOException {
        if (Files.notExists(work, LinkOption.NOFOLLOW_LINKS)) return;
        Path marker = work.resolve("kon-transaction");
        if (!Files.isDirectory(work, LinkOption.NOFOLLOW_LINKS)) {
            throw new IOException(UiText.tr("Directorio temporal desconocido: " + work,
                    "Unknown temporary directory: " + work));
        }
        if (!Files.isRegularFile(marker, LinkOption.NOFOLLOW_LINKS)) {
            // A crash between creating the workspace and writing its marker
            // leaves an empty directory. Discard only that; anything else is unknown.
            boolean empty = true;
            try (java.nio.file.DirectoryStream<Path> entries = Files.newDirectoryStream(work)) {
                empty = !entries.iterator().hasNext();
            }
            if (!empty) throw new IOException(UiText.tr("Directorio temporal desconocido: " + work,
                    "Unknown temporary directory: " + work));
            Files.delete(work);
            return;
        }
        Path committed = work.resolve("committed");
        if (Files.notExists(committed)) {
            for (String name : targets) {
                Path current = root.resolve(name);
                Path old = work.resolve("old").resolve(name);
                boolean hadOld = !Files.notExists(old, LinkOption.NOFOLLOW_LINKS);
                if (!hadOld && Files.notExists(work.resolve("absent").resolve(name))) continue;
                if (!Files.notExists(current, LinkOption.NOFOLLOW_LINKS)) {
                    Path staged = work.resolve("new").resolve(name);
                    Files.createDirectories(staged.getParent());
                    Files.move(current, staged);
                }
                if (hadOld) Files.move(old, current);
            }
        } else if (!Files.isRegularFile(committed, LinkOption.NOFOLLOW_LINKS)) {
            throw new IOException(UiText.tr("No se pudo verificar la instalación.",
                    "Could not verify the installation."));
        }
        // Keep the commit marker until every rollback record has gone.
        deleteTree(work.resolve("old"));
        deleteTree(work.resolve("absent"));
        deleteTree(work.resolve("new"));
        Files.deleteIfExists(committed);
        Files.delete(marker);
        Files.delete(work);
    }

    private static void deleteTree(Path path) throws IOException {
        if (Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS)) {
            try (java.nio.file.DirectoryStream<Path> entries = Files.newDirectoryStream(path)) {
                for (Path child : entries) deleteTree(child);
            }
        }
        try {
            Files.deleteIfExists(path);
        } catch (java.nio.file.AccessDeniedException denied) {
            if (File.separatorChar != '\\' || !Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS)
                    || !path.toFile().setWritable(true)) throw denied;
            Files.delete(path);
        }
    }

    @Override public void close() throws IOException {
        recover();
    }
}
