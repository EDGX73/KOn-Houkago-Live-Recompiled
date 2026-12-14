package com.edgx73.konrecompiled;

import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.ArrayList;
import java.util.Comparator;
import java.util.List;

/**
 * Reads the renderer actually chosen by the runtime from its own diagnostic
 * log: {@code analysis/native_interactive_<language>.log} contains
 * {@code native_renderer=vulkan_resident|cpu} at startup.
 *
 * <p>Runtime exports {@code kon_renderer_name()}; the JNI
 * {@code GameActivity.nativeRendererName()} is the primary source. The log and
 * the build marker remain fallbacks for an older runtime or before the first
 * backend choice ("unknown").
 */
final class RendererState {
    private RendererState() {
    }

    static String lastRenderer(File root) {
        final File directory = new File(root, "analysis");
        final File[] files = directory.listFiles((dir, name) ->
                name.startsWith("native_interactive_") && name.endsWith(".log"));
        if (files == null || files.length == 0) {
            return "";
        }
        final List<File> ordered = new ArrayList<>();
        for (File file : files) {
            if (file.isFile()) {
                ordered.add(file);
            }
        }
        ordered.sort(Comparator.comparingLong(File::lastModified).reversed());
        for (File file : ordered) {
            String renderer = "";
            try {
                for (String line : Files.readAllLines(file.toPath(), StandardCharsets.UTF_8)) {
                    if (line.startsWith("native_renderer=")) {
                        renderer = line.substring("native_renderer=".length()).trim().split("\\s+", 2)[0];
                    }
                }
            } catch (IOException ignored) {
            }
            if (!renderer.isEmpty()) {
                return renderer;
            }
        }
        return "";
    }

    static boolean isVulkanResident(File root) {
        final String active = lastRenderer(root);
        if (!active.isEmpty()) {
            return "vulkan_resident".equals(active);
        }
        return false;
    }

    /**
     * Before the first game run there is no log. The Vulkan build embeds the
     * NativeVulkanClear backend; this is only a build-capability fallback, and
     * the first real log overrides it (including a CPU fallback).
     */
    static boolean isVulkanResident(File root, File runtimeLibrary, String nativeName) {
        if (nativeName != null && !nativeName.isEmpty() && !"unknown".equals(nativeName)) {
            return "vulkan_resident".equals(nativeName);
        }
        return isVulkanResident(root, runtimeLibrary);
    }

    static boolean hasVulkanBuild(File runtimeLibrary) {
        return runtimeLibrary != null && runtimeLibrary.isFile()
                && contains(readBytes(runtimeLibrary), "NativeVulkanClear".getBytes(StandardCharsets.US_ASCII));
    }

    static boolean isVulkanResident(File root, File runtimeLibrary) {
        final String active = lastRenderer(root);
        if (!active.isEmpty()) {
            return "vulkan_resident".equals(active);
        }
        return hasVulkanBuild(runtimeLibrary);
    }

    private static byte[] readBytes(File file) {
        try {
            return Files.readAllBytes(file.toPath());
        } catch (IOException ignored) {
            return new byte[0];
        }
    }

    private static boolean contains(byte[] haystack, byte[] needle) {
        if (needle.length == 0 || haystack.length < needle.length) {
            return false;
        }
        outer:
        for (int i = 0; i <= haystack.length - needle.length; i++) {
            for (int j = 0; j < needle.length; j++) {
                if (haystack[i + j] != needle[j]) {
                    continue outer;
                }
            }
            return true;
        }
        return false;
    }
}
