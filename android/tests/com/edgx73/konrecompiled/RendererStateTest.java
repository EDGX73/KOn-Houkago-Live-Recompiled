package com.edgx73.konrecompiled;

import java.io.File;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.attribute.FileTime;

/** PC-only renderer log detection test. */
public final class RendererStateTest {
    private static void check(boolean condition, String message) {
        if (!condition) {
            throw new AssertionError(message);
        }
    }

    private static void log(Path root, String id, String text, long stamp) throws Exception {
        final Path file = root.resolve("analysis/native_interactive_" + id + ".log");
        Files.createDirectories(file.getParent());
        Files.write(file, text.getBytes(StandardCharsets.UTF_8));
        Files.setLastModifiedTime(file, FileTime.fromMillis(stamp));
    }

    public static void main(String[] args) throws Exception {
        final Path rootPath = Files.createTempDirectory("kon-renderer-test");
        final File root = rootPath.toFile();
        check("".equals(RendererState.lastRenderer(root)), "no log");
        check(!RendererState.isVulkanResident(root), "no log is not vulkan");

        log(rootPath, "en", "native_renderer_fallback=cpu reason=no shaderInt64\n"
                + "native_renderer=cpu raster_threads=4\n", 1000);
        check("cpu".equals(RendererState.lastRenderer(root)), "cpu log");
        log(rootPath, "ja", "native_renderer=vulkan_resident raster_threads=4\n", 2000);
        check("vulkan_resident".equals(RendererState.lastRenderer(root)), "newest vulkan log");
        check(RendererState.isVulkanResident(root), "vulkan resident");

        log(rootPath, "ja", "native_renderer=cpu raster_threads=4\n", 3000);
        check(!RendererState.isVulkanResident(root), "newest cpu wins");

        final Path buildRootPath = Files.createTempDirectory("kon-renderer-build");
        final File buildRoot = buildRootPath.toFile();
        final File cpuRuntime = buildRootPath.resolve("libkon_runtime_cpu.so").toFile();
        final File vkRuntime = buildRootPath.resolve("libkon_runtime_vk.so").toFile();
        Files.write(cpuRuntime.toPath(), "cpu backend".getBytes(StandardCharsets.US_ASCII));
        Files.write(vkRuntime.toPath(), "NativeVulkanClear".getBytes(StandardCharsets.US_ASCII));
        check(!RendererState.isVulkanResident(buildRoot, cpuRuntime), "cpu build fallback");
        check(RendererState.isVulkanResident(buildRoot, vkRuntime), "vulkan build fallback");
        check(RendererState.isVulkanResident(buildRoot, vkRuntime, "unknown"),
                "unknown uses build fallback");
        check(RendererState.isVulkanResident(buildRoot, vkRuntime, "vulkan_resident"),
                "native vulkan_resident is primary");
        check(!RendererState.isVulkanResident(buildRoot, vkRuntime, "cpu"),
                "native cpu overrides build");
        System.out.println("PASS RendererState: native name, cpu/vulkan, newest log, build fallback");
    }
}
