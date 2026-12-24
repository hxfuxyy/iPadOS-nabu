package org.hakios.installer;

import android.content.Context;
import android.net.Uri;
import java.io.ByteArrayOutputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.zip.GZIPInputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;
import org.json.JSONObject;

/** What the user picked: a ZIP with the system and its boot image, or the bare system image. */
final class HakiosPackage {
    static final String BOOT = "hakios-boot.img";
    String name, version = "";
    long size;
    byte[] boot;
    private Uri uri;
    private String entry;
    private boolean zip, gzip;

    private static boolean raw(String name) { return name.endsWith(".img") || name.endsWith(".apfs"); }
    private static boolean gzip(String name) { return name.endsWith(".img.gz") || name.endsWith(".apfs.gz"); }

    static HakiosPackage read(Context context, Shell shell, Uri uri, String filename) throws Exception {
        HakiosPackage info = new HakiosPackage();
        info.uri = uri;
        info.name = filename;
        String lower = filename.toLowerCase(Locale.ROOT);
        info.zip = lower.endsWith(".zip");
        JSONObject metadata = null;
        long actual = 0;
        if (info.zip) {
            try (ZipInputStream zip = new ZipInputStream(shell.track(context.getContentResolver().openInputStream(uri)))) {
                ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    shell.check();
                    if (entry.isDirectory()) { zip.closeEntry(); continue; }
                    String path = entry.getName(), ext = path.toLowerCase(Locale.ROOT);
                    if (path.equals("hakios.json")) {
                        if (metadata != null) throw new IOException(context.getString(R.string.bad_package));
                        metadata = json(context, zip);
                    } else if (path.equals(BOOT)) {
                        if (info.boot != null) throw new IOException(context.getString(R.string.bad_package));
                        info.boot = BootImage.readAll(zip);
                        BootImage.readArguments(info.boot);
                    } else if (raw(ext) || gzip(ext)) {
                        if (info.entry != null) throw new IOException(context.getString(R.string.bad_package));
                        info.entry = path;
                        info.gzip = gzip(ext);
                        InputStream payload = new FilterInputStream(zip) { @Override public void close() { } };
                        if (info.gzip) {
                            try (GZIPInputStream decoded = new GZIPInputStream(payload)) { actual = count(shell, decoded); }
                        } else actual = count(shell, payload);
                    } else throw new IOException(context.getString(R.string.bad_package));
                    zip.closeEntry();
                }
            }
            if (info.entry == null) throw new IOException(context.getString(R.string.bad_package));
        } else {
            if (!raw(lower)) throw new IOException(context.getString(R.string.bad_format));
            try (InputStream stream = shell.track(context.getContentResolver().openInputStream(uri))) { actual = count(shell, stream); }
        }
        long declared = -1;
        if (metadata != null) {
            info.name = metadata.optString("name", info.name);
            info.version = metadata.optString("version", "");
            declared = metadata.optLong("size", -1);
        }
        if (info.gzip && declared < 0) throw new IOException(context.getString(R.string.bad_package));
        info.size = declared < 0 ? actual : declared;
        if (actual != info.size || info.size <= 0 || info.size % 4096 != 0)
            throw new IOException(context.getString(R.string.damaged_package));
        return info;
    }

    InputStream open(Context context, Shell shell) throws IOException {
        InputStream stream = shell.track(context.getContentResolver().openInputStream(uri));
        if (!zip) return stream;
        ZipInputStream archive = new ZipInputStream(stream);
        try {
            ZipEntry next;
            while ((next = archive.getNextEntry()) != null) {
                shell.check();
                if (next.getName().equals(entry)) return gzip ? new GZIPInputStream(archive) : archive;
                archive.closeEntry();
            }
            throw new IOException(context.getString(R.string.damaged_package));
        } catch (RuntimeException | IOException e) { archive.close(); throw e; }
    }

    private static JSONObject json(Context context, InputStream stream) throws Exception {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        int n;
        while ((n = stream.read(buffer)) != -1) {
            if (bytes.size() + n > 65536) throw new IOException(context.getString(R.string.bad_package));
            bytes.write(buffer, 0, n);
        }
        try { return new JSONObject(bytes.toString(StandardCharsets.UTF_8.name())); }
        catch (Exception e) { throw new IOException(context.getString(R.string.bad_package), e); }
    }

    private static long count(Shell shell, InputStream stream) throws IOException {
        byte[] buffer = new byte[256 * 1024];
        long count = 0;
        int n;
        while ((n = stream.read(buffer)) != -1) {
            shell.check();
            count += n;
        }
        return count;
    }
}
