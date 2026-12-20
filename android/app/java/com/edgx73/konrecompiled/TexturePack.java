package com.edgx73.konrecompiled;

import java.io.*;
import java.util.Locale;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Import only the address-independent INI + PNG layout. Never extract user paths. */
final class TexturePack {
    private TexturePack() {}
    static File folder(File root, boolean enabled) {
        return new File(root, enabled ? "mods/hd" : "mods/-hd");
    }
    private static InstallTransaction transaction(File root) throws IOException {
        return new InstallTransaction(root, ".hd-import", "mods/hd", "mods/-hd");
    }

    static synchronized void recover(File root) throws IOException {
        transaction(root).close();
        // Older versions could leave hd-pending and hd-backup behind after an
        // interrupted import. hd-pending is always temporary; hd-backup is only
        // restored when no active or disabled package exists.
        removeLegacy(new File(root, "hd-pending").toPath());
        File legacy = new File(root, "hd-backup");
        File enabled = folder(root, true), disabled = folder(root, false);
        if (legacy.isDirectory()) {
            if (enabled.exists() || disabled.exists()) {
                removeLegacy(legacy.toPath());
            } else {
                java.nio.file.Files.createDirectories(disabled.toPath().getParent());
                java.nio.file.Files.move(legacy.toPath(), disabled.toPath());
            }
        }
    }

    private static void removeLegacy(java.nio.file.Path path) throws IOException {
        if (java.nio.file.Files.isDirectory(path, java.nio.file.LinkOption.NOFOLLOW_LINKS)) {
            try (java.nio.file.DirectoryStream<java.nio.file.Path> entries =
                         java.nio.file.Files.newDirectoryStream(path)) {
                for (java.nio.file.Path child : entries) removeLegacy(child);
            }
        }
        java.nio.file.Files.deleteIfExists(path);
    }

    static synchronized void toggle(File root) throws IOException {
        recover(root);
        boolean enabled = folder(root, true).isDirectory();
        if (!folder(root, enabled).renameTo(folder(root, !enabled)))
            throw new IOException(UiText.tr("No se pudo cambiar el estado del paquete HD.",
                    "Could not change the HD package state."));
    }
    static synchronized int install(File root, InputStream input) throws IOException {
        recover(root);
        if (folder(root, true).exists() && folder(root, false).exists()) {
            throw new IOException(UiText.tr(
                    "Hay dos paquetes HD. Conserva uno antes de importar otro.",
                    "There are two HD packages. Keep one before importing another."));
        }
        try (InstallTransaction tx = transaction(root)) {
            File staging = folder(tx.staging().toFile(), true);
            int count = extract(staging, input);
            tx.commit("mods/-hd");
            return count;
        }
    }

    private static int extract(File staging, InputStream input) throws IOException {
        File images = new File(staging, "textures");
        if (!images.mkdirs()) throw new IOException(
                UiText.tr("Falta espacio para el paquete HD.", "Not enough space for the HD package."));
        String prefix = null;
        int count = 0, entries = 0;
        long total = 0;
        byte[] buffer = new byte[65536];
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(input))) {
            for (ZipEntry e; (e=zip.getNextEntry())!=null;) {
                if (++entries > 10000) throw new IOException(
                        UiText.tr("El ZIP contiene demasiados archivos.",
                                "The ZIP contains too many files."));
                String name = e.getName().replace('\\','/').toLowerCase(Locale.ROOT);
                if (e.isDirectory()) continue;
                String base = name.substring(name.lastIndexOf('/')+1);
                boolean ini = base.equals("textures.ini");
                boolean png = name.endsWith("textures/"+base) && base.matches("00000000[0-9a-f]{16}\\.png");
                if (!ini && !png) throw new IOException(UiText.tr(
                        "Incluye en el ZIP solo textures.ini y la carpeta textures con sus PNG.",
                        "Include only textures.ini and the textures folder with its PNGs in the ZIP."));
                String parent = name.substring(0,name.length()-base.length()-(png?9:0));
                if (prefix == null) prefix = parent;
                if (!parent.equals(prefix)) throw new IOException(UiText.tr(
                        "Hay varios paquetes en el mismo ZIP.",
                        "There are several packages in the same ZIP."));
                File out = new File(ini ? staging : images, base);
                if (!out.createNewFile()) throw new IOException(
                        UiText.tr("Hay archivos repetidos en el ZIP.",
                                "There are duplicate files in the ZIP."));
                int size = 0;
                try (OutputStream stream = new BufferedOutputStream(new FileOutputStream(out))) {
                    for (int n; (n=zip.read(buffer))!=-1;) {
                        size += n;
                        total += n;
                        if (size > (ini ? 2097152 : 67108864) || total > 2147483648L)
                            throw new IOException(UiText.tr("El paquete supera el límite de tamaño.",
                                    "The package exceeds the size limit."));
                        stream.write(buffer,0,n);
                    }
                }
                if (png) {
                    try (DataInputStream data = new DataInputStream(new FileInputStream(out))) {
                        if (data.readLong()!=0x89504E470D0A1A0AL) throw new IOException(
                                UiText.tr("PNG no válido.", "Invalid PNG."));
                    }
                    ++count;
                }
            }
            File ini = new File(staging,"textures.ini");
            if (!ini.isFile() || count==0) throw new IOException(UiText.tr(
                    "Se necesita un ZIP con textures.ini y textures/*.png.",
                    "A ZIP with textures.ini and textures/*.png is required."));
            boolean hash = false, address = false, options = false;
            try (BufferedReader lines = new BufferedReader(new InputStreamReader(new FileInputStream(ini),"UTF-8"))) {
                for (String line; (line=lines.readLine())!=null;) {
                    line = line.split("[#;]",2)[0].replaceAll("\\s+","").toLowerCase(Locale.ROOT);
                    if (line.startsWith("[")) options = line.equals("[options]");
                    if (!options) continue;
                    if (line.startsWith("hash=")) hash = line.equals("hash=xxh64");
                    if (line.startsWith("ignoreaddress=")) address = line.equals("ignoreaddress=true");
                }
            }
            if (!hash || !address) throw new IOException(UiText.tr(
                    "Este paquete requiere xxh64 e ignoreAddress=true.",
                    "This package requires xxh64 and ignoreAddress=true."));
            return count;
        }
    }
}
