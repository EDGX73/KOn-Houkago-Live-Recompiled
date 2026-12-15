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
    static void toggle(File root) throws IOException {
        boolean enabled = folder(root, true).isDirectory();
        if (!folder(root, enabled).renameTo(folder(root, !enabled)))
            throw new IOException("No se pudo cambiar el estado del paquete HD.");
    }
    private static void remove(File dir) throws IOException {
        if (!dir.exists()) return;
        File[] children = dir.listFiles();
        if (children != null) for (File child : children) remove(child);
        if (!dir.delete()) throw new IOException("No se pudo limpiar el paquete temporal.");
    }
    static int install(File root, InputStream input) throws IOException {
        File staging = new File(root, "hd-pending");
        File images = new File(staging,"textures");
        File backup = new File(root,"hd-backup");
        File target = folder(root,true);
        File previous = target.isDirectory() ? target : folder(root,false);
        if (backup.exists() && !previous.exists() && !backup.renameTo(previous))
            throw new IOException("No se pudo recuperar el paquete anterior.");
        remove(staging);
        if (!images.mkdirs()) throw new IOException("Falta espacio para el paquete HD.");
        String prefix = null;
        int count = 0, entries = 0;
        long total = 0;
        byte[] buffer = new byte[65536];
        try (ZipInputStream zip = new ZipInputStream(new BufferedInputStream(input))) {
            for (ZipEntry e; (e=zip.getNextEntry())!=null;) {
                if (++entries > 10000) throw new IOException("El ZIP contiene demasiados archivos.");
                String name = e.getName().replace('\\','/').toLowerCase(Locale.ROOT);
                if (e.isDirectory()) continue;
                String base = name.substring(name.lastIndexOf('/')+1);
                boolean ini = base.equals("textures.ini");
                boolean png = name.endsWith("textures/"+base) && base.matches("00000000[0-9a-f]{16}\\.png");
                if (!ini && !png) throw new IOException("Incluye en el ZIP solo textures.ini y la carpeta textures con sus PNG.");
                String parent = name.substring(0,name.length()-base.length()-(png?9:0));
                if (prefix == null) prefix = parent;
                if (!parent.equals(prefix)) throw new IOException("Hay varios paquetes en el mismo ZIP.");
                File out = new File(ini ? staging : images, base);
                if (!out.createNewFile()) throw new IOException("Hay archivos repetidos en el ZIP.");
                int size = 0;
                try (OutputStream stream = new BufferedOutputStream(new FileOutputStream(out))) {
                    for (int n; (n=zip.read(buffer))!=-1;) {
                        size += n;
                        total += n;
                        if (size > (ini ? 2097152 : 67108864) || total > 2147483648L)
                            throw new IOException("El paquete supera el límite de tamaño.");
                        stream.write(buffer,0,n);
                    }
                }
                if (png) {
                    try (DataInputStream data = new DataInputStream(new FileInputStream(out))) {
                        if (data.readLong()!=0x89504E470D0A1A0AL) throw new IOException("PNG no válido.");
                    }
                    ++count;
                }
            }
            File ini = new File(staging,"textures.ini");
            if (!ini.isFile() || count==0) throw new IOException("Se necesita un ZIP con textures.ini y textures/*.png.");
            boolean hash = false, address = false, options = false;
            try (BufferedReader lines = new BufferedReader(new InputStreamReader(new FileInputStream(ini),"UTF-8"))) {
                for (String line; (line=lines.readLine())!=null;) {
                    line = line.split("[#;]",2)[0].replaceAll("\\s+","").toLowerCase(Locale.ROOT);
                    if (line.startsWith("[")) options = line.equals("[options]");
                    if (!options) continue;
                    if (line.equals("hash=xxh64")) hash = true;
                    if (line.equals("ignoreaddress=true")) address = true;
                }
            }
            if (!hash || !address) throw new IOException("Este paquete requiere xxh64 e ignoreAddress=true.");
            if (!target.getParentFile().isDirectory() && !target.getParentFile().mkdirs())
                throw new IOException("No se pudo crear la carpeta de paquetes.");
            remove(backup);
            if (previous.exists() && !previous.renameTo(backup))
                throw new IOException("No se pudo conservar el paquete anterior.");
            if (!staging.renameTo(target)) {
                if (backup.exists()) backup.renameTo(previous);
                throw new IOException("No se pudo activar el paquete HD.");
            }
            remove(backup);
            return count;
        } finally {
            remove(staging);
        }
    }
}
