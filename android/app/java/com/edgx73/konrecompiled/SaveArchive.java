package com.edgx73.konrecompiled;

import java.io.BufferedOutputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Enumeration;
import java.util.HashSet;
import java.util.Set;
import java.util.zip.CRC32;
import java.util.zip.ZipEntry;
import java.util.zip.ZipFile;
import java.util.zip.ZipOutputStream;

/** Only the game's userdata and config directories participate in backups. */
final class SaveArchive {
    private static final String[] ROOTS = {"userdata", "config"};
    private static final long MAX_IMPORT_BYTES = 512L * 1024 * 1024;
    private static final int MAX_ENTRIES = 50_000;

    static final class ImportResult {
        final int files;
        final File backup;

        ImportResult(int files, File backup) {
            this.files = files;
            this.backup = backup;
        }
    }

    private SaveArchive() {}

    interface Destination {
        OutputStream open() throws IOException;
    }

    /** Open the user's document only after a complete local backup exists. */
    static int exportDocument(File gameRoot, File cache, Destination destination) throws IOException {
        Path temp = Files.createTempFile(cache.toPath(), "kon-export-", ".zip");
        try {
            int files;
            try (OutputStream local = Files.newOutputStream(temp)) {
                files = exportTo(gameRoot, local);
            }
            try (OutputStream output = destination.open()) {
                if (output == null) throw new IOException(
                        UiText.tr("No se pudo abrir el archivo de destino.",
                                "Could not open the destination file."));
                Files.copy(temp, output);
            }
            return files;
        } finally {
            Files.deleteIfExists(temp);
        }
    }

    private static InstallTransaction transaction(File gameRoot) throws IOException {
        return new InstallTransaction(gameRoot, ".save-import", ROOTS);
    }

    static synchronized void recover(File gameRoot) throws IOException {
        transaction(gameRoot).close();
    }

    static synchronized int exportTo(File gameRoot, OutputStream output) throws IOException {
        recover(gameRoot);
        int files = zipRoots(gameRoot, output);
        if (files == 0) throw new IOException(
                UiText.tr("No hay partidas ni ajustes para exportar.",
                        "There are no saves or settings to export."));
        return files;
    }

    static synchronized ImportResult importFrom(File gameRoot, File cache, InputStream input)
            throws IOException {
        try (InstallTransaction tx = transaction(gameRoot)) {
            Path staging = tx.staging();
            // The document provider may not permit a second read. Require a
            // complete ZIP directory before making any change to live data.
            Path archive = staging.resolve("input.zip");
            try (OutputStream out = Files.newOutputStream(archive)) {
                copy(input, out, MAX_IMPORT_BYTES + (16L << 20), null);
            }
            int files = extract(archive, staging);
            File backup = File.createTempFile("kon-backup-", ".zip", cache);
            try {
                zipRoots(gameRoot, Files.newOutputStream(backup.toPath()));
            } catch (IOException error) {
                Files.deleteIfExists(backup.toPath());
                throw error;
            }
            tx.commit();
            return new ImportResult(files, backup);
        }
    }

    private static int extract(Path archive, Path staging) throws IOException {
        Set<String> names = new HashSet<>();
        long remaining = MAX_IMPORT_BYTES;
        int files = 0;
        try (ZipFile zip = new ZipFile(archive.toFile())) {
            if (zip.size() > MAX_ENTRIES) throw new IOException(
                    UiText.tr("Demasiadas entradas en el ZIP.", "Too many entries in the ZIP."));
            Enumeration<? extends ZipEntry> entries = zip.entries();
            while (entries.hasMoreElements()) {
                ZipEntry entry = entries.nextElement();
                String name = checkedName(entry.getName());
                if (entry.isDirectory()) continue;
                if (!names.add(name)) throw new IOException(
                        UiText.tr("Archivo repetido en el ZIP.", "Duplicate file in the ZIP."));
                if (entry.getSize() > remaining) throw new IOException(
                        UiText.tr("El ZIP supera el límite de tamaño.",
                                "The ZIP exceeds the size limit."));
                Path target = staging.resolve(name);
                Files.createDirectories(target.getParent());
                CRC32 crc = new CRC32();
                try (InputStream in = zip.getInputStream(entry);
                     OutputStream out = Files.newOutputStream(target, StandardOpenOption.CREATE_NEW)) {
                    long size = copy(in, out, remaining, crc);
                    if (size != entry.getSize() || crc.getValue() != entry.getCrc()) {
                        throw new IOException(
                                UiText.tr("Hay un archivo dañado en el ZIP.",
                                        "There is a damaged file in the ZIP."));
                    }
                    remaining -= size;
                }
                files++;
            }
        }
        if (files == 0 || remaining == MAX_IMPORT_BYTES) {
            throw new IOException(UiText.tr("El archivo no contiene partidas ni ajustes.",
                    "The file does not contain saves or settings."));
        }
        return files;
    }

    private static String checkedName(String name) throws IOException {
        String normalized = name.replace('\\', '/');
        if (!(normalized.startsWith("userdata/") || normalized.startsWith("config/"))
                || normalized.contains("//") || normalized.indexOf(':') >= 0
                || normalized.indexOf('\0') >= 0) {
            throw new IOException(UiText.tr("El ZIP contiene una ruta no permitida.",
                    "The ZIP contains a disallowed path."));
        }
        String[] parts = normalized.split("/");
        if (parts.length > 64) throw new IOException(
                UiText.tr("Demasiados niveles de carpetas en el ZIP.",
                        "Too many folder levels in the ZIP."));
        for (String part : parts) {
            if (part.equals("..") || part.equals(".")) throw new IOException(
                    UiText.tr("Ruta no permitida.", "Disallowed path."));
        }
        return normalized;
    }

    private static long copy(InputStream in, OutputStream out, long limit, CRC32 crc) throws IOException {
        byte[] buffer = new byte[65536];
        long total = 0;
        for (int n; (n = in.read(buffer)) != -1;) {
            total += n;
            if (total > limit) throw new IOException(
                    UiText.tr("El ZIP supera el límite de tamaño.",
                            "The ZIP exceeds the size limit."));
            if (crc != null) crc.update(buffer, 0, n);
            out.write(buffer, 0, n);
        }
        return total;
    }

    private static int zipRoots(File root, OutputStream output) throws IOException {
        ExportBudget budget = new ExportBudget();
        try (ZipOutputStream zip = new ZipOutputStream(new BufferedOutputStream(output))) {
            for (String name : ROOTS) {
                File dir = new File(root, name);
                if (!Files.notExists(dir.toPath(), java.nio.file.LinkOption.NOFOLLOW_LINKS)) {
                    addTree(zip, dir, name, budget);
                }
            }
            if (budget.files > 0 && budget.remaining == MAX_IMPORT_BYTES) {
                throw new IOException(UiText.tr("Todos los archivos están vacíos.",
                        "All files are empty."));
            }
        }
        return budget.files;
    }

    private static final class ExportBudget {
        int files;
        long remaining = MAX_IMPORT_BYTES;
    }

    private static void addTree(ZipOutputStream zip, File file, String name, ExportBudget budget)
            throws IOException {
        if (Files.isSymbolicLink(file.toPath())) throw new IOException(
                UiText.tr("Enlace no admitido en la copia.", "Symlink not allowed in the backup."));
        if (file.isDirectory()) {
            checkedName(name + "/");
            File[] children = file.listFiles();
            if (children == null) throw new IOException(
                    UiText.tr("No se pudo leer " + name, "Could not read " + name));
            for (File child : children) addTree(zip, child, name + "/" + child.getName(), budget);
            return;
        }
        if (!file.isFile()) throw new IOException(
                UiText.tr("No se pudo leer " + name, "Could not read " + name));
        if (++budget.files > MAX_ENTRIES) throw new IOException(
                UiText.tr("Demasiadas entradas en el ZIP.", "Too many entries in the ZIP."));
        zip.putNextEntry(new ZipEntry(checkedName(name)));
        try (InputStream input = Files.newInputStream(file.toPath())) {
            budget.remaining -= copy(input, zip, budget.remaining, null);
        }
        zip.closeEntry();
    }
}
