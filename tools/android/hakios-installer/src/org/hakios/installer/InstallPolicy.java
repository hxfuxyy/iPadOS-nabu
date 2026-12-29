package org.hakios.installer;

import java.util.regex.Matcher;
import java.util.regex.Pattern;

/** Pure policy, shared by direct and file-backed installs and host-side checks. */
final class InstallPolicy {
    /** Starting from the other boot slot stays off until it has been tried on a tablet. */
    static final boolean SLOT_START = false;
    static final long GIB = 1L << 30;
    static final int MIN_GB = 2;
    static final long DEFAULT_USERDATA_GIB = 16;
    static final long ANDROID_MARGIN = 5 * GIB;
    private static final Pattern TERMINAL = Pattern.compile("(?:\\x1b)?\\[[0-9;]*[mK]");
    private static final Pattern SPACE_ERROR = Pattern.compile("\\berror\\s+code\\s*[:=]?\\s*([23])\\b", Pattern.CASE_INSENSITIVE);
    private static final Pattern USERDATA = Pattern.compile("create\\s+userdata\\s+(\\d{1,3})\\s*%", Pattern.CASE_INSENSITIVE);
    private static final Pattern SYSTEM = Pattern.compile("(?:write|writing|create)\\s+system(?:\\s+image)?\\s+(\\d{1,3})\\s*%", Pattern.CASE_INSENSITIVE);
    static boolean spaceRefusal(String output) { return SPACE_ERROR.matcher(output).find(); }
    static long smaller(long gb) {
        return gb <= MIN_GB ? 0 : Math.max(MIN_GB, gb > 16 ? gb * 3 / 4 : gb - 2);
    }
    static long chosenUserdata(long preferred, long available) {
        return available < MIN_GB ? 0 : Math.max(MIN_GB, Math.min(preferred, available));
    }
    static long maxUserdata(long free, long oldDsu, long image, long reserve, boolean staged) {
        long available = free + Math.min(oldDsu, Long.MAX_VALUE - free) - reserve;
        if (available < image) return 0;
        available -= image;
        if (staged) {
            if (available < image) return 0;
            available -= image;
        }
        return Math.min(512, available / GIB);
    }
    static String command(long image, long userdataGb, boolean staged, String stagedPath) {
        String install = "gsi_tool install --no-reboot --gsi-size " + image + " --userdata-size " + userdataGb * GIB;
        return staged ? "set -o pipefail; cat \"" + stagedPath + "\" | " + install : install;
    }
    static String cleanOutput(String line) { return TERMINAL.matcher(line).replaceAll(""); }
    static boolean isInstalled(String output) {
        return Pattern.compile("(?m)^installed[ \\t]*\\r?$").matcher(output).find();
    }
    static String failureSummary(String output) {
        String summary = "";
        for (String raw : output.split("[\\r\\n]+")) {
            String line = cleanOutput(raw).trim();
            if (line.startsWith("Could not ") || line.startsWith("Failed to ")) return line;
            if (!line.isEmpty() && allocationPercent(line) < 0 && systemPercent(line) < 0) summary = line;
        }
        return summary.isEmpty() ? "See Details for command output." : summary;
    }
    static int allocationPercent(String line) { return percentage(USERDATA, line); }
    static int systemPercent(String line) { return percentage(SYSTEM, line); }
    private static int percentage(Pattern pattern, String line) {
        Matcher match = pattern.matcher(line);
        return match.find() ? Math.min(100, Integer.parseInt(match.group(1))) : -1;
    }
}
