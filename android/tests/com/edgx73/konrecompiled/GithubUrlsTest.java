package com.edgx73.konrecompiled;

/** Host test for the HTTPS GitHub allow-list, including redirects. */
public final class GithubUrlsTest {
    private static void check(boolean ok, String what) {
        if (!ok) throw new AssertionError(what);
    }

    public static void main(String[] args) {
        for (final String host : new String[]{"api.github.com", "github.com",
                "objects.githubusercontent.com", "release-assets.githubusercontent.com"}) {
            check(GithubUrls.parseAllowed("https://" + host + "/x") != null, "allowed " + host);
        }
        check(GithubUrls.parseAllowed("http://github.com/x") == null, "http rejected");
        check(GithubUrls.parseAllowed("file:///data/x") == null, "file rejected");
        check(GithubUrls.parseAllowed("https://github.com.evil.example/x") == null, "suffix host rejected");
        check(GithubUrls.parseAllowed("https://evil.example/github.com") == null, "other host rejected");
        check(GithubUrls.parseAllowed("https://github.com@evil.example/x") == null, "user info rejected");
        check(GithubUrls.parseAllowed("https://github.com:443/x") != null, "same host with port allowed");

        check("https://github.com/x".equals(
                GithubUrls.resolveRedirect("https://api.github.com/repos/x", "https://github.com/x")),
                "allowed absolute redirect");
        check("https://api.github.com/repos/y".equals(
                GithubUrls.resolveRedirect("https://api.github.com/repos/x", "/repos/y")),
                "allowed relative redirect");
        check(GithubUrls.resolveRedirect("https://api.github.com/repos/x", "//evil.example/y") == null,
                "scheme-relative redirect rejected");
        check(GithubUrls.resolveRedirect("https://api.github.com/repos/x", "http://github.com/y") == null,
                "downgrade redirect rejected");
        check(GithubUrls.resolveRedirect("https://api.github.com/repos/x", "https://evil.example/y") == null,
                "foreign redirect rejected");
        check(GithubUrls.resolveRedirect("https://api.github.com/repos/x", "") == null,
                "empty redirect rejected");

        for (final int code : new int[]{301, 302, 303, 307, 308}) {
            check(GithubUrls.isRedirect(code), "redirect code " + code);
        }
        for (final int code : new int[]{200, 300, 304, 400, 404}) {
            check(!GithubUrls.isRedirect(code), "not a redirect code " + code);
        }
        System.out.println("PASS GithubUrls: HTTPS GitHub hosts only, redirects rechecked");
    }
}
