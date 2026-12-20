package com.edgx73.konrecompiled;

import java.net.URI;
import java.net.URISyntaxException;
import java.util.Arrays;
import java.util.HashSet;
import java.util.Locale;
import java.util.Set;

/**
 * HTTPS and GitHub host allow-list for update URLs, including every redirect.
 * No Android imports: the host tests cover it.
 */
final class GithubUrls {
    static final int MAX_REDIRECTS = 10;
    private static final Set<String> HOSTS = new HashSet<>(Arrays.asList(
            "api.github.com",
            "github.com",
            "objects.githubusercontent.com",
            "release-assets.githubusercontent.com"));

    private GithubUrls() {
    }

    /** Parsed URL when it is HTTPS on an allowed GitHub host, otherwise null. */
    static URI parseAllowed(String url) {
        if (url == null) {
            return null;
        }
        try {
            final URI uri = new URI(url);
            return allowed(uri) ? uri : null;
        } catch (URISyntaxException | RuntimeException error) {
            return null;
        }
    }

    static boolean allowed(URI uri) {
        if (uri == null || uri.isOpaque()) {
            return false;
        }
        if (!"https".equalsIgnoreCase(uri.getScheme())) {
            return false;
        }
        if (uri.getRawUserInfo() != null) {
            return false;
        }
        final String host = uri.getHost();
        return host != null && HOSTS.contains(host.toLowerCase(Locale.ROOT));
    }

    /**
     * Resolves a redirect Location against the current allowed URL and checks
     * the target with the same HTTPS/host rules. Returns null if not allowed.
     */
    static String resolveRedirect(String current, String location) {
        if (location == null || location.trim().isEmpty()) {
            return null;
        }
        final URI base = parseAllowed(current);
        if (base == null) {
            return null;
        }
        try {
            final URI target = base.resolve(location.trim());
            return allowed(target) ? target.toString() : null;
        } catch (IllegalArgumentException error) {
            return null;
        }
    }

    static boolean isRedirect(int code) {
        return code == 301 || code == 302 || code == 303 || code == 307 || code == 308;
    }
}
