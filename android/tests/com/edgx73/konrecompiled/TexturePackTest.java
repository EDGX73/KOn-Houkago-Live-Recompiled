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
                archive("xxh64","other/textures.ini"),new byte[0]}) {
            try {
                TexturePack.install(root,new ByteArrayInputStream(bad));
                throw new AssertionError("Accepted invalid ZIP");
            } catch (IOException expected) {
                check(original.length()==8 && !TexturePack.folder(root,true).exists());
                check(!new File(root,"hd-pending").exists() && !new File(root,"outside.txt").exists());
            }
        }
        TexturePack.toggle(root);
        check(new File(TexturePack.folder(root,true),"textures/"+PNG).length()==8);
        if (args.length>0) try (InputStream real=new FileInputStream(args[0])) {
            int count=TexturePack.install(root,real);
            check(count>0);
            System.out.println("Imported PNGs: "+count);
        }
        System.out.println("PASS TexturePack");
    }
}
