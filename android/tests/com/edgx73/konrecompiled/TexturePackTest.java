package com.edgx73.konrecompiled;

import java.io.*;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.zip.*;

public final class TexturePackTest {
    private static final String PNG = "00000000123456789abcdef0.png";
    private static byte[] archive(String hash, String extra) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        try (ZipOutputStream zip = new ZipOutputStream(bytes)) {
            zip.putNextEntry(new ZipEntry("pack/textures.ini"));
            zip.write(("[options]\nhash = "+hash+" # comment\nignoreAddress = true\n").getBytes(StandardCharsets.UTF_8));
            zip.putNextEntry(new ZipEntry("pack/textures/"+PNG));
            new DataOutputStream(zip).writeLong(0x89504E470D0A1A0AL);
            if (extra != null) zip.putNextEntry(new ZipEntry(extra));
        }
        return bytes.toByteArray();
    }
    static void check(boolean ok) {
        if (!ok) throw new AssertionError("Unexpected texture pack state");
    }
    public static void main(String[] args) throws IOException {
        File root=Files.createTempDirectory("kon-textures").toFile();
        check(TexturePack.install(root,new ByteArrayInputStream(archive("xxh64",null)))==1);
        TexturePack.toggle(root);
        File original=new File(TexturePack.folder(root,false),"textures/"+PNG);
        for (byte[] bad : new byte[][]{archive("quick",null),archive("xxh64","../outside.txt"),
                archive("xxh64\nhash=quick", null), archive("xxh64","other/textures.ini"),new byte[0]}) {
            try {
                TexturePack.install(root,new ByteArrayInputStream(bad));
                throw new AssertionError("Accepted invalid ZIP");
            } catch (IOException expected) {
                check(original.length()==8 && !TexturePack.folder(root,true).exists());
                check(!new File(root,".hd-import").exists() && !new File(root,"outside.txt").exists());
            }
        }
        TexturePack.toggle(root);
        check(new File(TexturePack.folder(root,true),"textures/"+PNG).length()==8);
        // Leftovers from interrupted 0.6.0 imports are cleaned; a backup with
        // no active package is restored, and an empty workspace without a
        // marker (crash during its creation) does not block the app.
        File legacy=Files.createTempDirectory("kon-textures-legacy").toFile();
        check(new File(legacy,"hd-pending/textures").mkdirs());
        Files.writeString(new File(legacy,"hd-pending/textures/junk.bin").toPath(),"junk");
        check(new File(legacy,"hd-backup/textures").mkdirs());
        check(new File(legacy,"mods/-hd/textures").mkdirs());
        check(new File(legacy,".hd-import").mkdir());
        TexturePack.recover(legacy);
        check(!new File(legacy,"hd-pending").exists() && !new File(legacy,"hd-backup").exists());
        check(!new File(legacy,".hd-import").exists() && new File(legacy,"mods/-hd/textures").isDirectory());
        File backupOnly=Files.createTempDirectory("kon-textures-backup").toFile();
        check(new File(backupOnly,"hd-backup/textures").mkdirs());
        TexturePack.recover(backupOnly);
        check(new File(backupOnly,"mods/-hd/textures").isDirectory() && !new File(backupOnly,"hd-backup").exists());
        if (args.length>0) try (InputStream real=new FileInputStream(args[0])) {
            int count=TexturePack.install(root,real);
            check(count>0);
            System.out.println("Imported PNGs: "+count);
        }
        System.out.println("PASS TexturePack");
    }
}
