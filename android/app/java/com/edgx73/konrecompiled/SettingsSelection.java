package com.edgx73.konrecompiled;

/**
 * Pure save decision for {@link SettingsActivity}: which language and logic FPS
 * to write, and whether the language group has no selection.
 *
 * <p>No Android imports, so it runs on the PC with javac/java. It keeps the
 * language validation blind to the FPS and scale groups: only the checked
 * language tag reaches it.
 */
final class SettingsSelection {
    private SettingsSelection() {
    }

    static final class Choice {
        /** True when there are discs but the language group has no selection. */
        final boolean languageMissing;
        /** Language tag to save, or null to leave config/settings.ini unchanged. */
        final String language;
        /** 30 or 60. */
        final int fps;

        Choice(boolean languageMissing, String language, int fps) {
            this.languageMissing = languageMissing;
            this.language = language;
            this.fps = fps;
        }
    }

    /**
     * @param hasDiscs        any installed language is available
     * @param checkedLanguage tag of the checked language radio, or null
     * @param checkedFps      tag of the checked FPS radio, or -1
     * @param currentFps      value already in settings.ini
     */
    static Choice choose(boolean hasDiscs, String checkedLanguage, int checkedFps, int currentFps) {
        return new Choice(hasDiscs && checkedLanguage == null, checkedLanguage,
                normalFps(checkedFps, currentFps));
    }

    static int normalFps(int checkedFps, int currentFps) {
        return checkedFps == 30 || checkedFps == 60 || checkedFps == 120 ? checkedFps : currentFps;
    }

    /**
     * Same decision with the manual choices the screen offers (30/60/120 plus
     * the real screen rate). A checked value outside the list keeps currentFps.
     */
    static Choice choose(boolean hasDiscs, String checkedLanguage, int checkedFps,
                         int currentFps, int[] allowedFps) {
        return new Choice(hasDiscs && checkedLanguage == null, checkedLanguage,
                normalFps(checkedFps, currentFps, allowedFps));
    }

    static int normalFps(int checkedFps, int currentFps, int[] allowedFps) {
        if (allowedFps != null) {
            for (int fps : allowedFps) {
                if (fps == checkedFps) {
                    return checkedFps;
                }
            }
        }
        return currentFps;
    }
}
