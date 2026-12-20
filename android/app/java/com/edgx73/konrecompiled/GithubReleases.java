package com.edgx73.konrecompiled;

import android.content.Context;
import android.content.pm.PackageInfo;
import android.content.pm.PackageManager;
import android.content.pm.Signature;
import android.content.pm.SigningInfo;
import android.os.Build;

import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.net.HttpURLConnection;
import java.net.URI;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * GitHub release lookup and APK download for the public app.
 *
 * <p>Only stable releases (draft=false, prerelease=false) that publish both a
 * {@code *-android.apk} asset and {@code manifest-android.json} are considered.
 * All network work runs on a caller-provided thread; this class never touches
 * the UI thread and never deletes filesDir.
 */
final class GithubReleases {
    /** Same repository as KON_GITHUB_REPO in src/kon_version.h (checked by the build). */
    static final String API =
            "https://api.github.com/repos/EDGX73/KOn-Houkago-Live-Recompiled/releases?per_page=20";
    static final String RELEASES_API =
            "https://api.github.com/repos/EDGX73/KOn-Houkago-Live-Recompiled/releases";
    static final int RELEASE_PAGE_SIZE = 30;
    static final int MAX_RELEASE_PAGES = 3;

    private static final int CONNECT_TIMEOUT_MS = 20_000;
    private static final int READ_TIMEOUT_MS = 60_000;
    private static final int MAX_RELEASES_JSON = 8 * 1024 * 1024;
    private static final int MAX_MANIFEST_JSON = 1024 * 1024;
    private static final long MAX_APK_BYTES = 256L * 1024 * 1024;

    interface Progress {
        void onProgress(int percent);
    }

    static final class Release {
        final String tag;
        final String apkUrl;
        final String apkName;
        final String manifestUrl;
        final String body;
        final String publishedAt;
        final String htmlUrl;

        Release(String tag, String apkUrl, String apkName, String manifestUrl) {
            this(tag, apkUrl, apkName, manifestUrl, "", "", "");
        }

        Release(String tag, String apkUrl, String apkName, String manifestUrl,
                String body, String publishedAt, String htmlUrl) {
            this.tag = tag;
            this.apkUrl = apkUrl;
            this.apkName = apkName;
            this.manifestUrl = manifestUrl;
            this.body = body == null ? "" : body;
            this.publishedAt = publishedAt == null ? "" : publishedAt;
            this.htmlUrl = htmlUrl == null ? "" : htmlUrl;
        }
    }

    private GithubReleases() {
    }

    /** Newest stable release that has both Android assets, or null. */
    static Release findLatest() throws IOException, JSONException {
        return parseLatest(httpText(API, MAX_RELEASES_JSON));
    }

    /** Same selection for a captured response, without making a network request. */
    static Release parseLatest(String body) throws JSONException {
        final JSONArray releases = new JSONArray(body);
        for (int i = 0; i < releases.length(); i++) {
            final JSONObject release = releases.optJSONObject(i);
            if (release == null) {
                continue;
            }
            if (release.optBoolean("draft", false) || release.optBoolean("prerelease", false)) {
                continue;
            }
            final String tag = release.optString("tag_name", "");
            final JSONArray assets = release.optJSONArray("assets");
            if (assets == null) {
                continue;
            }
            String apkUrl = null;
            String apkName = null;
            String manifestUrl = null;
            for (int a = 0; a < assets.length(); a++) {
                final JSONObject asset = assets.optJSONObject(a);
                if (asset == null) {
                    continue;
                }
                final String name = asset.optString("name", "");
                final String url = asset.optString("browser_download_url", "");
                if (url.isEmpty()) {
                    continue;
                }
                if (name.endsWith("-android.apk") && apkUrl == null) {
                    apkUrl = url;
                    apkName = name;
                } else if (name.equals("manifest-android.json")) {
                    manifestUrl = url;
                }
            }
            if (apkUrl != null && manifestUrl != null) {
                return new Release(tag, apkUrl, apkName, manifestUrl,
                        ReleaseBoard.cleanField(release.optString("body", ""),
                                ReleaseBoard.MAX_BODY_CHARS),
                        ReleaseBoard.cleanField(release.optString("published_at", ""), 64).trim(),
                        ReleaseBoard.cleanField(release.optString("html_url", ""),
                                ReleaseBoard.MAX_FIELD_CHARS).trim());
            }
        }
        return null;
    }

    /**
     * All published releases (no drafts), newest first, with bounded plain-text
     * fields for the local release history screen. At most three pages are
     * requested; a later-page failure keeps the pages already read.
     */
    static List<ReleaseBoard.Entry> fetchReleaseBoard() throws IOException, JSONException {
        final List<ReleaseBoard.Entry> entries = new ArrayList<>();
        for (int page = 1; page <= MAX_RELEASE_PAGES && entries.size() < ReleaseBoard.MAX_RELEASES; page++) {
            final String url = RELEASES_API + "?per_page=" + RELEASE_PAGE_SIZE + "&page=" + page;
            final JSONArray releases;
            try {
                releases = new JSONArray(httpText(url, MAX_RELEASES_JSON));
            } catch (IOException | JSONException error) {
                if (page == 1) {
                    throw error;
                }
                break;
            }
            if (releases.length() == 0) {
                break;
            }
            for (int i = 0; i < releases.length() && entries.size() < ReleaseBoard.MAX_RELEASES; i++) {
                final JSONObject release = releases.optJSONObject(i);
                if (release == null || release.optBoolean("draft", false)) {
                    continue;
                }
                final String tag = ReleaseBoard.cleanField(
                        release.optString("tag_name", ""), 120).trim();
                if (tag.isEmpty()) {
                    continue;
                }
                final String name = release.optString("name", "");
                final String body = release.optString("body", "");
                final String published = release.optString("published_at", "");
                final String date = published.isEmpty()
                        ? release.optString("created_at", "") : published;
                entries.add(new ReleaseBoard.Entry(tag, name, date,
                        release.optString("html_url", ""), body,
                        release.optBoolean("prerelease", false),
                        release.optBoolean("draft", false)));
            }
            if (releases.length() < RELEASE_PAGE_SIZE) {
                break;
            }
        }
        return ReleaseBoard.selectPublished(entries);
    }

    static UpdateManifest fetchManifest(String url) throws IOException, JSONException {
        return UpdateManifest.parse(httpText(url, MAX_MANIFEST_JSON));
    }

    /**
     * Downloads the APK into cacheDir and verifies its size and SHA-256 against
     * the manifest. The package name, versionCode and signing certificate are
     * verified afterwards by {@link #verifyApk}.
     */
    static File downloadApk(Context context, Release release, UpdateManifest manifest,
                            Progress progress) throws IOException {
        final File target = new File(context.getCacheDir(),
                "kon-update-" + manifest.versionCode + ".apk");
        final File part = new File(context.getCacheDir(),
                "kon-update-" + manifest.versionCode + ".apk.part");
        if (part.exists() && !part.delete()) {
            throw new IOException(UiText.tr("no se pudo limpiar la descarga anterior",
                    "could not clean up the previous download"));
        }
        if (target.exists() && !target.delete()) {
            throw new IOException(UiText.tr("no se pudo reemplazar el APK anterior en la caché",
                    "could not replace the previous APK in the cache"));
        }
        if (manifest.size > 0 && context.getCacheDir().getUsableSpace() < manifest.size + (8L << 20)) {
            throw new IOException(UiText.tr("no hay espacio suficiente en la caché para el APK",
                    "not enough space in the cache for the APK"));
        }

        final HttpURLConnection connection = open(release.apkUrl);
        try {
            final int code = connection.getResponseCode();
            if (code != HttpURLConnection.HTTP_OK) {
                throw new IOException(describeHttp(code));
            }
            final long expected = connection.getContentLengthLong();
            if (expected > 0 && expected != manifest.size) {
                throw new IOException(UiText.tr("el tamaño del APK no coincide con el manifiesto",
                        "the APK size does not match the manifest"));
            }
            final MessageDigest digest = sha256();
            long done = 0L;
            int lastPercent = -1;
            try (InputStream in = new BufferedInputStream(connection.getInputStream());
                 OutputStream out = new BufferedOutputStream(new FileOutputStream(part))) {
                final byte[] buffer = new byte[1 << 16];
                int read;
                while ((read = in.read(buffer)) > 0) {
                    out.write(buffer, 0, read);
                    digest.update(buffer, 0, read);
                    done += read;
                    if (done > MAX_APK_BYTES) {
                        throw new IOException(UiText.tr("el APK descargado es demasiado grande",
                                "the downloaded APK is too large"));
                    }
                    if (manifest.size > 0) {
                        final int percent = (int) Math.min(100L, done * 100L / manifest.size);
                        if (percent != lastPercent) {
                            lastPercent = percent;
                            progress.onProgress(percent);
                        }
                    }
                }
            }
            if (done != manifest.size) {
                throw new IOException(UiText.tr("la descarga está incompleta",
                        "the download is incomplete"));
            }
            final String actual = toHex(digest.digest());
            if (!actual.equalsIgnoreCase(manifest.sha256)) {
                throw new IOException(UiText.tr("el SHA-256 del APK no coincide con el manifiesto",
                        "the APK SHA-256 does not match the manifest"));
            }
            if (!part.renameTo(target)) {
                throw new IOException(UiText.tr("no se pudo mover el APK descargado",
                        "could not move the downloaded APK"));
            }
            return target;
        } catch (IOException | RuntimeException error) {
            // A partially written file must never survive a failed check.
            //noinspection ResultOfMethodCallIgnored
            part.delete();
            throw error;
        } finally {
            connection.disconnect();
        }
    }

    /**
     * Checks the archive with PackageManager: package name, versionCode and the
     * signing certificate (GET_SIGNING_CERTIFICATES on API 28+, GET_SIGNATURES
     * on 26-27). The certificate must match the installed app, so a different
     * key can never replace this installation.
     */
    static void verifyApk(Context context, File apk, UpdateManifest manifest) throws IOException {
        final PackageManager manager = context.getPackageManager();
        final int flags = Build.VERSION.SDK_INT >= Build.VERSION_CODES.P
                ? PackageManager.GET_SIGNING_CERTIFICATES
                : PackageManager.GET_SIGNATURES;
        final PackageInfo archive = manager.getPackageArchiveInfo(apk.getAbsolutePath(), flags);
        if (archive == null) {
            throw new IOException(UiText.tr("Android no pudo leer el APK descargado",
                    "Android could not read the downloaded APK"));
        }
        if (!context.getPackageName().equals(archive.packageName)) {
            throw new IOException(UiText.tr("el APK pertenece a otra aplicación",
                    "the APK belongs to another application"));
        }
        final long archiveVersion = Build.VERSION.SDK_INT >= Build.VERSION_CODES.P
                ? archive.getLongVersionCode()
                : archive.versionCode;
        if (archiveVersion != manifest.versionCode) {
            throw new IOException(UiText.tr("el versionCode del APK no coincide con el manifiesto",
                    "the APK versionCode does not match the manifest"));
        }
        final String archiveSigner = firstSignerSha256(archive);
        final PackageInfo installed;
        try {
            installed = manager.getPackageInfo(context.getPackageName(), flags);
        } catch (PackageManager.NameNotFoundException error) {
            throw new IOException(UiText.tr("no se pudo leer la firma de la app instalada",
                    "could not read the installed app signature"), error);
        }
        final String installedSigner = firstSignerSha256(installed);
        if (!archiveSigner.equals(installedSigner)) {
            throw new IOException(UiText.tr("la firma del APK no coincide con la de esta instalación",
                    "the APK signature does not match this installation"));
        }
        if (!manifest.signature.isEmpty() && !manifest.signature.equalsIgnoreCase(archiveSigner)) {
            throw new IOException(UiText.tr("la firma del APK no coincide con el manifiesto",
                    "the APK signature does not match the manifest"));
        }
    }

    private static String firstSignerSha256(PackageInfo info) throws IOException {
        final Signature[] signatures;
        if (Build.VERSION.SDK_INT >= Build.VERSION_CODES.P) {
            final SigningInfo signing = info.signingInfo;
            if (signing == null) {
                throw new IOException(UiText.tr("el APK no declara firma",
                        "the APK does not declare a signature"));
            }
            signatures = signing.hasMultipleSigners()
                    ? signing.getApkContentsSigners()
                    : signing.getSigningCertificateHistory();
        } else {
            signatures = info.signatures;
        }
        if (signatures == null || signatures.length == 0) {
            throw new IOException(UiText.tr("el APK no declara firma",
                    "the APK does not declare a signature"));
        }
        return toHex(sha256().digest(signatures[0].toByteArray()));
    }

    private static String httpText(String url, int maxBytes) throws IOException {
        final HttpURLConnection connection = open(url);
        try {
            final int code = connection.getResponseCode();
            if (code != HttpURLConnection.HTTP_OK) {
                throw new IOException(describeHttp(code));
            }
            try (InputStream in = connection.getInputStream()) {
                return readAll(in, maxBytes);
            }
        } finally {
            connection.disconnect();
        }
    }

    private static HttpURLConnection open(String url) throws IOException {
        String current = url;
        for (int redirects = 0; redirects <= GithubUrls.MAX_REDIRECTS; redirects++) {
            final URI uri = GithubUrls.parseAllowed(current);
            if (uri == null) {
                throw new IOException(UiText.tr("dirección de actualización no permitida",
                        "update address not allowed"));
            }
            final HttpURLConnection connection;
            try {
                connection = (HttpURLConnection) uri.toURL().openConnection();
            } catch (IllegalArgumentException error) {
                throw new IOException(UiText.tr("dirección de actualización no permitida",
                        "update address not allowed"), error);
            }
            connection.setConnectTimeout(CONNECT_TIMEOUT_MS);
            connection.setReadTimeout(READ_TIMEOUT_MS);
            connection.setInstanceFollowRedirects(false);
            connection.setRequestProperty("Accept", "application/vnd.github+json, application/octet-stream");
            connection.setRequestProperty("User-Agent", "KOn-Houkago-Live-Recompiled-Android");
            final int code = connection.getResponseCode();
            if (!GithubUrls.isRedirect(code)) {
                return connection;
            }
            final String location = connection.getHeaderField("Location");
            connection.disconnect();
            if (redirects == GithubUrls.MAX_REDIRECTS) {
                break;
            }
            final String next = GithubUrls.resolveRedirect(current, location);
            if (next == null) {
                throw new IOException(UiText.tr("redirección de actualización no permitida",
                        "update redirect not allowed"));
            }
            current = next;
        }
        throw new IOException(UiText.tr("demasiadas redirecciones al buscar la actualización",
                "too many redirects while checking for the update"));
    }

    private static String readAll(InputStream in, int maxBytes) throws IOException {
        final ByteArrayOutputStream out = new ByteArrayOutputStream();
        final byte[] buffer = new byte[1 << 16];
        int read;
        int total = 0;
        while ((read = in.read(buffer)) > 0) {
            total += read;
            if (total > maxBytes) {
                throw new IOException(UiText.tr("la respuesta de GitHub es demasiado grande",
                        "the GitHub response is too large"));
            }
            out.write(buffer, 0, read);
        }
        return new String(out.toByteArray(), StandardCharsets.UTF_8);
    }

    private static String describeHttp(int code) {
        if (code == 403 || code == 429) {
            return UiText.tr(
                    "GitHub ha limitado las consultas (HTTP " + code + "). Inténtalo más tarde",
                    "GitHub has rate-limited requests (HTTP " + code + "). Try again later");
        }
        if (code == 404) {
            return UiText.tr("no se encontró el repositorio de actualizaciones (HTTP 404)",
                    "the updates repository was not found (HTTP 404)");
        }
        return UiText.tr("GitHub respondió HTTP " + code, "GitHub responded HTTP " + code);
    }

    private static MessageDigest sha256() {
        try {
            return MessageDigest.getInstance("SHA-256");
        } catch (NoSuchAlgorithmException error) {
            throw new IllegalStateException(UiText.tr("SHA-256 no disponible",
                    "SHA-256 not available"), error);
        }
    }

    private static String toHex(byte[] bytes) {
        final StringBuilder out = new StringBuilder(bytes.length * 2);
        for (byte value : bytes) {
            out.append(String.format(Locale.ROOT, "%02x", value & 0xFF));
        }
        return out.toString();
    }
}
