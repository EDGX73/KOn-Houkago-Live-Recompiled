package com.edgx73.konrecompiled;

import java.io.BufferedInputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** Private game.kon packs produced on the player's PC. */
final class GamePack {
    static final String ELF_SHA256 =
            "eda890135ea4aee1a8d0a82b2f00a7159060c58498a6705df7518b36e46b85b1";
    private static final String MODULE = "modules/libkon_game.so";
    private static final String ELF = "analysis/executables/pkon.elf";
    private static final String METADATA = "modules/libkon_game.json";

    private GamePack() {}

    private static InstallTransaction transaction(File root) throws IOException {
        return new InstallTransaction(root, ".game-import", MODULE, ELF, METADATA);
    }

    interface Assets {
        InputStream open(String name) throws IOException;
    }

    /** Private APKs can carry one or both files. Never overwrite an installed file. */
    static synchronized void installBundled(File root, Assets assets, String abi) throws IOException {
        try (InstallTransaction tx = transaction(root)) {
            boolean changed = false;
            for (String name : new String[]{ELF, MODULE}) {
                if (new File(root, name).exists()) continue;
                InputStream asset;
                try {
                    asset = assets.open(new File(name).getName());
                } catch (java.io.FileNotFoundException missing) {
                    continue;
                }
                try (InputStream input = asset) {
                    Path next = tx.staging().resolve(name);
                    copy(input, next, name.equals(ELF) ? 16L << 20 : 128L << 20);
                    File file = next.toFile();
                    boolean valid = name.equals(ELF) ? ELF_SHA256.equals(TuCache.sha256(file))
                            : matchesAbi(file, abi);
                    if (!valid || !file.setReadOnly()) throw new IOException("Recurso no válido: " + name);
                    changed = true;
                }
            }
            if (changed) tx.commit();
        }
    }

    static String supportedAbi(String[] candidates) {
        for (String candidate : candidates) {
            if ("arm64-v8a".equals(candidate) || "x86_64".equals(candidate)) return candidate;
        }
        throw new IllegalStateException("ABI no soportada: " + String.join(",", candidates));
    }

    static synchronized void installBuilt(File root, File source, String abi, String metadata)
            throws IOException {
        if (!matchesAbi(source, abi)) throw new IOException("Falta el módulo enlazado para " + abi);
        try (InstallTransaction tx = transaction(root)) {
            Path incoming = tx.staging();
            Path module = incoming.resolve(MODULE);
            Files.createDirectories(module.getParent());
            Files.copy(source.toPath(), module);
            Files.write(incoming.resolve(METADATA), metadata.getBytes(StandardCharsets.UTF_8));
            if (!module.toFile().setReadOnly()) throw new IOException("No se pudo proteger el módulo.");
            tx.commit();
        }
        // A leftover build intermediate may be reused or removed by the next build.
        source.delete();
    }

    static synchronized int importFrom(InputStream input, File root, String abi) throws IOException {
        try (InstallTransaction tx = transaction(root)) {
            Path staging = tx.staging();
            File module = staging.resolve(MODULE).toFile();
            File elf = staging.resolve(ELF).toFile();
            try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(input))) {
                int count = 0;
                for (ZipEntry entry; (entry = zip.getNextEntry()) != null;) {
                    if (++count > 32) throw new IOException("Demasiadas entradas en el paquete.");
                    if (entry.isDirectory()) continue;
                    String name = new File(entry.getName()).getName();
                    if ("libkon_game.so".equals(name)) copy(zip, module.toPath(), 128L << 20);
                    else if ("pkon.elf".equals(name)) copy(zip, elf.toPath(), 16L << 20);
                    else throw new IOException("Archivo inesperado en el paquete de juego.");
                }
            }
            if (!module.isFile() || !elf.isFile()) {
                throw new IOException("El paquete debe contener libkon_game.so y pkon.elf.");
            }
            if (module.length() < (1L << 20) || !matchesAbi(module, abi)) {
                throw new IOException("El módulo de juego no corresponde a " + abi + ".");
            }
            if (!ELF_SHA256.equals(TuCache.sha256(elf))) {
                throw new IOException("El ejecutable no corresponde a ULJM05709.");
            }
            if (!module.setReadOnly() || !elf.setReadOnly()) {
                throw new IOException("No se pudo proteger el módulo y el ejecutable.");
            }
            tx.commit(METADATA);
            return 2;
        }
    }

    static boolean matchesAbi(File file, String abi) throws IOException {
        if (!file.isFile() || file.length() < 1024) return false;
        try (RandomAccessFile input = new RandomAccessFile(file, "r")) {
            if (input.readInt() != 0x7f454c46 || input.read() != 2 || input.read() != 1) return false;
            input.seek(18);
            int machine = input.read() | (input.read() << 8);
            return ("arm64-v8a".equals(abi) && machine == 0xb7)
                    || ("x86_64".equals(abi) && machine == 0x3e);
        }
    }

    private static void copy(InputStream input, Path file, long limit) throws IOException {
        Files.createDirectories(file.getParent());
        if (Files.exists(file)) throw new IOException("Archivo repetido en el paquete de juego.");
        try (OutputStream out = Files.newOutputStream(file, StandardOpenOption.CREATE_NEW)) {
            byte[] buffer = new byte[65536];
            for (int n; (n = input.read(buffer)) != -1;) {
                limit -= n;
                if (limit < 0) throw new IOException("Entrada del paquete demasiado grande.");
                out.write(buffer, 0, n);
            }
        }
    }
}
