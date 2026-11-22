package org.hakios.installer;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Bundle;
import android.os.StatFs;
import android.provider.OpenableColumns;
import android.view.WindowManager;
import android.text.InputType;
import android.widget.Button;
import android.widget.SeekBar;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.widget.EditText;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import org.json.JSONObject;

import java.io.ByteArrayOutputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.nio.charset.StandardCharsets;
import java.util.Locale;
import java.util.concurrent.CancellationException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;
import java.util.concurrent.TimeUnit;
import java.util.zip.GZIPInputStream;
import java.util.zip.ZipEntry;
import java.util.zip.ZipInputStream;

/** No storage permissions: SAF supplies a reopenable stream, su supplies gsi_tool. */
public final class MainActivity extends Activity {
    private static final int PICK = 1;
    private static final String TEMP = "/data/local/tmp/hakios.img";
    private static final long MARGIN = 5L * 1024 * 1024 * 1024;     // what Android keeps for itself
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Object processLock = new Object();
    private volatile boolean cancelled;
    private volatile Process activeProcess;
    private InputStream activeInput;
    private boolean trusted, busy, installed, allowCancel;
    private boolean cancellationOpen;
    private TextView state, details, progressText, instructions;
    private Button retry, pick, install, cancel, reboot, remove;
    private ProgressBar progress;
    private EditText dataGb;
    private SeekBar dataBar;
    private TextView spaceInfo, steps, percent;
    private volatile long existingDsu = 0, maxGb = 0;
    private static final int BG = 0xFF0F1115, CARD = 0xFF1B1F27, TEXT = 0xFFE8EAED, DIM = 0xFF9AA0A6, ACCENT = 0xFF4C8DFF;
    private static final long GIB = 1L << 30;
    private PackageInfo selected;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (20 * getResources().getDisplayMetrics().density);
        body.setPadding(pad, pad, pad, pad);
        // Target 35 draws edge-to-edge: keep every control outside system bars.
        body.setOnApplyWindowInsetsListener((v, insets) -> {
            android.graphics.Insets bars = insets.getInsets(
                    android.view.WindowInsets.Type.systemBars() | android.view.WindowInsets.Type.displayCutout());
            v.setPadding(pad + bars.left, pad + bars.top, pad + bars.right, pad + bars.bottom);
            return insets;
        });
        ScrollView scroll = new ScrollView(this);
        scroll.setBackgroundColor(BG);
        scroll.addView(body);
        setContentView(scroll);
        TextView title = label(body, getString(R.string.app_name));
        title.setTextSize(28);
        title.setTypeface(Typeface.DEFAULT_BOLD);
        TextView sub = label(body, getString(R.string.subtitle));
        sub.setTextColor(DIM);

        LinearLayout c1 = card(body, getString(R.string.card_status));
        state = label(c1, "");
        state.setTextSize(16);
        retry = button(c1, R.string.retry, () -> checkRoot());

        LinearLayout c2 = card(body, getString(R.string.card_image));
        TextView formats = label(c2, getString(R.string.formats));
        formats.setTextColor(DIM);
        pick = button(c2, R.string.pick, () -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, PICK);
        });
        details = label(c2, "");

        LinearLayout c3 = card(body, getString(R.string.card_space));
        spaceInfo = label(c3, getString(R.string.space_unknown));
        spaceInfo.setTextColor(DIM);
        dataBar = new SeekBar(this);
        dataBar.setMax(0);
        c3.addView(dataBar);
        dataGb = new EditText(this);
        dataGb.setInputType(InputType.TYPE_CLASS_NUMBER);
        dataGb.setText("16");
        dataGb.setTextColor(TEXT);
        dataGb.setTextSize(22);
        c3.addView(dataGb);
        dataBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int value, boolean user) {
                if (user) dataGb.setText(String.valueOf(value + 2));
            }
            @Override public void onStartTrackingTouch(SeekBar bar) {}
            @Override public void onStopTrackingTouch(SeekBar bar) {}
        });

        LinearLayout c4 = card(body, getString(R.string.card_install));
        install = button(c4, R.string.install, () -> confirm(R.string.install_confirm, this::startInstall));
        steps = label(c4, "");
        percent = label(c4, "");
        percent.setTextSize(34);
        percent.setTypeface(Typeface.DEFAULT_BOLD);
        percent.setTextColor(ACCENT);
        progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        progress.setMax(1000);
        progress.setScaleY(3f);
        c4.addView(progress);
        progressText = label(c4, "");
        progressText.setTextColor(DIM);
        cancel = button(c4, R.string.cancel, () -> {
            if (requestCancel()) {
                cancel.setEnabled(false);
                state.setText(R.string.cancelling);
            }
        });

        LinearLayout c5 = card(body, getString(R.string.card_after));
        instructions = label(c5, getString(R.string.instructions));
        instructions.setTextColor(DIM);
        reboot = button(c5, R.string.reboot, () -> confirm(R.string.reboot_confirm,
                () -> maintenance(true)));
        remove = button(c5, R.string.remove, () -> confirm(R.string.remove_confirm,
                () -> maintenance(false)));
        checkRoot();
    }

    private LinearLayout card(LinearLayout body, String heading) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        int pad = (int) (16 * getResources().getDisplayMetrics().density);
        card.setPadding(pad, pad, pad, pad);
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(CARD);
        shape.setCornerRadius(18 * getResources().getDisplayMetrics().density);
        card.setBackground(shape);
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(LinearLayout.LayoutParams.MATCH_PARENT,
                LinearLayout.LayoutParams.WRAP_CONTENT);
        lp.topMargin = pad;
        body.addView(card, lp);
        TextView h = label(card, heading);
        h.setTextSize(18);
        h.setTypeface(Typeface.DEFAULT_BOLD);
        return card;
    }
    private TextView label(LinearLayout body, String value) {
        TextView view = new TextView(this);
        view.setTextColor(TEXT);
        view.setText(value);
        view.setTextIsSelectable(true);
        view.setPadding(0, 8, 0, 8);
        body.addView(view);
        return view;
    }
    private Button button(LinearLayout body, int text, Runnable action) {
        Button view = new Button(this);
        view.setText(text);
        view.setOnClickListener(v -> action.run());
        body.addView(view);
        return view;
    }
    private void confirm(int message, Runnable action) {
        new AlertDialog.Builder(this).setMessage(message)
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(R.string.yes, (d, w) -> action.run()).show();
    }
    private void controls() {
        retry.setEnabled(!busy);
        pick.setEnabled(trusted && !busy);
        install.setEnabled(trusted && !busy && selected != null);
        cancel.setEnabled(busy && trusted && allowCancel && !cancelled);
        reboot.setEnabled(trusted && !busy && installed);
        // Also permits removing an old or partial DSU after an app restart.
        remove.setEnabled(trusted && !busy);
    }
    private void setBusy(boolean value, boolean keepScreen) {
        busy = value;
        if (!value) allowCancel = false;
        if (keepScreen) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        controls();
    }
    private void checkRoot() {
        trusted = false;
        cancelled = false;
        state.setText(R.string.checking);
        setBusy(true, false);
        worker.execute(() -> {
            try {
                Result root;
                try { root = command("id", 15000, true); }
                catch (Exception e) { throw new IOException(getString(R.string.root_needed), e); }
                if (root.code != 0 || !root.output.matches("(?s).*\\buid=0(?:\\D.*|$)")) {
                    throw new IOException(getString(R.string.root_needed));
                }
                String device = command("getprop ro.product.device", 10000, false).require().trim();
                if (!"nabu".equals(device)) throw new IOException(getString(R.string.unsupported, device));
                runOnUiThread(() -> { trusted = true; state.setText(R.string.ready); refreshSpace(); });
            } catch (Exception e) { showError(e); }
            finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setBusy(false, false));
            }
        });
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (request != PICK || result != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        selected = null;
        details.setText("");
        cancelled = false;
        state.setText(R.string.reading);
        allowCancel = true;
        synchronized (processLock) { cancellationOpen = true; }
        setBusy(true, false);
        worker.execute(() -> {
            try {
                String name = null;
                try (Cursor cursor = getContentResolver().query(uri,
                        new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
                    if (cursor != null && cursor.moveToFirst()) name = cursor.getString(0);
                }
                if (name == null) throw new IOException(getString(R.string.bad_format));
                PackageInfo info = inspect(uri, name);
                synchronized (processLock) {
                    checkCancelled();
                    cancellationOpen = false;
                }
                runOnUiThread(() -> {
                    selected = info;
                    installed = false;
                    instructions.setText("");
                    details.setText(getString(R.string.details, info.name, info.version, info.size));
                    refreshSpace();
                    state.setText(R.string.ready);
                });
            } catch (CancellationException e) {
                runOnUiThread(() -> state.setText(R.string.ready));
            } catch (Exception e) { showError(e); }
            finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setBusy(false, false));
            }
        });
    }

    private static final class PackageInfo {
        Uri uri;
        String name, version, entry;
        boolean zip, gzip;
        long size;
    }
    private static boolean raw(String name) { return name.endsWith(".img") || name.endsWith(".apfs"); }
    private static boolean gzip(String name) { return name.endsWith(".img.gz") || name.endsWith(".apfs.gz"); }
    private InputStream open(Uri uri) throws IOException {
        InputStream stream = getContentResolver().openInputStream(uri);
        if (stream == null) throw new IOException("Cannot open document");
        InputStream tracked = new FilterInputStream(stream) {
            @Override public void close() throws IOException {
                try { super.close(); }
                finally {
                    synchronized (processLock) { if (activeInput == this) activeInput = null; }
                }
            }
        };
        synchronized (processLock) {
            if (!cancelled) { activeInput = tracked; return tracked; }
        }
        tracked.close();
        throw new CancellationException("Cancelled");
    }
    private PackageInfo inspect(Uri uri, String filename) throws Exception {
        PackageInfo info = new PackageInfo();
        info.uri = uri;
        info.name = filename;
        info.version = getString(R.string.unknown);
        String lower = filename.toLowerCase(Locale.ROOT);
        info.zip = lower.endsWith(".zip");
        JSONObject metadata = null;
        long actual = 0;
        if (info.zip) {
            try (ZipInputStream zip = new ZipInputStream(open(uri))) {
                ZipEntry entry;
                while ((entry = zip.getNextEntry()) != null) {
                    checkCancelled();
                    if (entry.isDirectory()) { zip.closeEntry(); continue; }
                    String path = entry.getName();
                    String ext = path.toLowerCase(Locale.ROOT);
                    if (path.equals("hakios.json")) {
                        if (metadata != null) throw new IOException(getString(R.string.bad_zip));
                        metadata = readMetadata(zip);
                    } else if (raw(ext) || gzip(ext)) {
                        if (info.entry != null) throw new IOException(getString(R.string.bad_zip));
                        info.entry = path;
                        info.gzip = gzip(ext);
                        // Do not let the decoder close the surrounding ZIP stream.
                        InputStream payload = new FilterInputStream(zip) {
                            @Override public void close() { }
                        };
                        if (info.gzip) {
                            try (GZIPInputStream decoded = new GZIPInputStream(payload)) { actual = count(decoded); }
                        } else { actual = count(payload); }
                    } else throw new IOException(getString(R.string.bad_zip));
                    zip.closeEntry();
                }
            }
            if (info.entry == null) throw new IOException(getString(R.string.bad_zip));
        } else {
            if (!raw(lower)) throw new IOException(getString(gzip(lower)
                    ? R.string.missing_size : R.string.bad_format));
            try (InputStream stream = open(uri)) { actual = count(stream); }
        }
        Long declared = null;
        if (metadata != null) {
            if (metadata.has("name")) {
                if (!(metadata.get("name") instanceof String)) throw new IOException(getString(R.string.bad_metadata));
                info.name = metadata.getString("name");
            }
            if (metadata.has("version")) {
                if (!(metadata.get("version") instanceof String)) throw new IOException(getString(R.string.bad_metadata));
                info.version = metadata.getString("version");
            }
            if (metadata.has("size")) {
                Object value = metadata.get("size");
                // Reject rounding, decimal values, strings, null, and overflow.
                if (!(value instanceof Long) && !(value instanceof Integer))
                    throw new IOException(getString(R.string.bad_metadata));
                declared = ((Number) value).longValue();
            }
        }
        if (info.gzip && declared == null) throw new IOException(getString(R.string.missing_size));
        info.size = declared == null ? actual : declared;
        if (info.size <= 0 || info.size % 4096 != 0 || info.size > Long.MAX_VALUE - MARGIN)
            throw new IOException(getString(R.string.bad_size));
        if (actual != info.size) throw new IOException(getString(R.string.changed));
        return info;
    }
    private JSONObject readMetadata(InputStream stream) throws Exception {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        int n;
        while ((n = stream.read(buffer)) != -1) {
            checkCancelled();
            if (bytes.size() + n > 65536) throw new IOException(getString(R.string.bad_metadata));
            bytes.write(buffer, 0, n);
        }
        try { return new JSONObject(bytes.toString(StandardCharsets.UTF_8.name())); }
        catch (Exception e) { throw new IOException(getString(R.string.bad_metadata), e); }
    }
    private long count(InputStream stream) throws IOException {
        byte[] buffer = new byte[128 * 1024];
        long count = 0;
        int n;
        while ((n = stream.read(buffer)) != -1) {
            checkCancelled();
            if (count > Long.MAX_VALUE - n) throw new IOException(getString(R.string.bad_size));
            count += n;
        }
        return count;
    }
    private InputStream image(PackageInfo info) throws IOException {
        InputStream stream = open(info.uri);
        if (!info.zip) return stream;
        ZipInputStream zip = new ZipInputStream(stream);
        try {
            ZipEntry entry;
            while ((entry = zip.getNextEntry()) != null) {
                checkCancelled();
                if (entry.getName().equals(info.entry))
                    return info.gzip ? new GZIPInputStream(zip) : zip;
                zip.closeEntry();
            }
            throw new IOException(getString(R.string.changed));
        } catch (RuntimeException | IOException e) { zip.close(); throw e; }
    }

    private void startInstall() {
        if (!trusted || busy || selected == null) return;
        PackageInfo info = selected;
        long gb;
        try { gb = Long.parseLong(dataGb.getText().toString().trim()); } catch (NumberFormatException e) { gb = -1; }
        if (gb < 2 || gb > 512 || (maxGb > 0 && gb > maxGb)) { Toast.makeText(this, getString(R.string.data_size_bad, maxGb), Toast.LENGTH_LONG).show(); return; }
        final long dataBytes = gb * GIB;
        cancelled = false;
        installed = false;
        state.setText(R.string.installing);
        allowCancel = true;
        synchronized (processLock) { cancellationOpen = true; }
        progress.setProgress(0);
        setBusy(true, true);
        worker.execute(() -> {
            boolean touchedDsu = false;
            boolean tempAttempted = false;
            try {
                // the old image first: its space counts as free for the new one
                step(0);
                String status = command("gsi_tool status", 15000, true).require();
                touchedDsu = true;
                if (status.startsWith("installed")) command("gsi_tool wipe", 120000, true).require();
                checkSpace(info.size + dataBytes);
                step(1);
                // Android's gsid may refuse a size the free space allows (error 2: its own reserve; 3: free space too
                // scattered): the next smaller size is tried, 2 GiB less each time, down to 2 GiB
                long tryBytes = dataBytes;
                String installCommand = null;
                IOException lastRefusal = null;
                for (; tryBytes >= 2 * GIB; tryBytes -= 2 * GIB) {
                    installCommand = "gsi_tool install --gsi-size " + info.size + " --userdata-size " + tryBytes;
                    final long gbNow = tryBytes / GIB;
                    runOnUiThread(() -> state.setText(getString(R.string.trying_size, gbNow)));
                    try {
                        pipe(info, installCommand);
                        lastRefusal = null;
                        break;
                    } catch (IOException e) {
                        String m = String.valueOf(e.getMessage());
                        if (!(m.contains("error code 2") || m.contains("error code 3"))) { lastRefusal = e; break; }
                        lastRefusal = e;
                        checkCancelled();
                        commandUncancelled("gsi_tool wipe; rm -f /data/gsi/dsu/*", 120000);
                    }
                }
                final long gotGb = tryBytes / GIB;
                runOnUiThread(() -> dataGb.setText(String.valueOf(gotGb)));
                try {
                    if (lastRefusal != null) throw lastRefusal;
                } catch (IOException directFailure) {
                    checkCancelled();
                    runOnUiThread(() -> state.setText(R.string.fallback));
                    command("gsi_tool wipe", 120000, true).require();
                    checkSpace(2 * info.size + dataBytes);
                    // Reserve with noclobber: do not overwrite or remove an existing file.
                    commandUncancelled("umask 077; set -C; : > " + TEMP, 15000).require();
                    tempAttempted = true;
                    pipe(info, "cat > " + TEMP);
                    try {
                        command("cat " + TEMP + " | " + installCommand, 7200000, true).require();
                    } catch (IOException fallbackFailure) {
                        throw new IOException("Direct stream: " + directFailure.getMessage()
                                + "\nFallback: " + fallbackFailure.getMessage(), fallbackFailure);
                    }
                    command("rm -f " + TEMP, 15000, true).require();
                    tempAttempted = false;
                }
                checkCancelled();
                step(2);
                command("gsi_tool disable", 30000, true).require();
                String finalStatus = command("gsi_tool status", 15000, true).require();
                synchronized (processLock) {
                    checkCancelled();
                    cancellationOpen = false;
                }
                runOnUiThread(() -> {
                    installed = true;
                    step(3);
                    percent.setText("100%");
                    refreshSpace();
                    state.setText(getString(R.string.done, finalStatus));
                    instructions.setText(R.string.instructions);
                });
            } catch (Exception failure) {
                String cleanup = "";
                if (touchedDsu) {
                    try { commandUncancelled("gsi_tool wipe", 120000).require(); }
                    catch (Exception e) { cleanup += e.getMessage(); }
                }
                if (tempAttempted) {
                    try { commandUncancelled("rm -f " + TEMP, 15000).require(); }
                    catch (Exception e) { cleanup += "\n" + e.getMessage(); }
                }
                if (!cleanup.isEmpty()) {
                    showError(new IOException(failure.getMessage() + "\n"
                            + getString(R.string.cleanup_failed, cleanup)));
                } else if (cancelled) {
                    int message = touchedDsu ? R.string.cancelled : R.string.ready;
                    runOnUiThread(() -> state.setText(message));
                } else showError(failure);
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setBusy(false, false));
            }
        });
    }
    /* free space in /data, plus what the DSU already takes (it is removed first), minus the image and Android's 5 GiB */
    private void refreshSpace() {
        if (!trusted) return;
        worker.execute(() -> {
            long existing = 0;
            try {
                Result r = command("du -sk /data/gsi/dsu 2>/dev/null | cut -f1", 15000, true);
                existing = Long.parseLong(r.output.trim().isEmpty() ? "0" : r.output.trim().split("\\s+")[0]) * 1024;
            } catch (Exception ignored) { }
            long free = new StatFs("/data").getAvailableBytes();
            long image = selected != null ? selected.size : 0;
            long max = (free + existing - image - MARGIN) / GIB;
            existingDsu = existing;
            maxGb = Math.max(0, Math.min(512, max));
            long fe = existing;
            runOnUiThread(() -> {
                spaceInfo.setText(getString(R.string.space_info, free / (double) GIB, fe / (double) GIB,
                        image / (double) GIB, maxGb));
                dataBar.setMax((int) Math.max(0, maxGb - 2));
                dataGb.setText(String.valueOf(maxGb));           // the most, by default
                dataBar.setProgress((int) Math.max(0, maxGb - 2));
            });
        });
    }
    private void step(int which) {
        runOnUiThread(() -> {
            String[] names = { getString(R.string.step_wipe), getString(R.string.step_write), getString(R.string.step_finish) };
            StringBuilder b = new StringBuilder();
            for (int i = 0; i < names.length; i++) b.append(i < which ? "✓  " : i == which ? "▶  " : "○  ").append(names[i]).append('\n');
            steps.setText(b.toString().trim());
        });
    }
    private void checkSpace(long size) throws IOException {
        if (new StatFs("/data").getAvailableBytes() < size + MARGIN)
            throw new IOException(getString(R.string.no_space));
    }
    private void pipe(PackageInfo info, String shell) throws IOException, InterruptedException {
        checkCancelled();
        Process process = start(shell, true, true);
        Capture capture = new Capture(process.getInputStream());
        Capture errors = new Capture(process.getErrorStream());
        Thread drain = new Thread(capture, "su-output");
        Thread drainErrors = new Thread(errors, "su-errors");
        drain.start();
        drainErrors.start();
        // Bound even a stalled gsi_tool or a blocked stdin write.
        Thread watchdog = new Thread(() -> {
            try {
                if (!process.waitFor(2, TimeUnit.HOURS)) process.destroyForcibly();
            } catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
        }, "install-timeout");
        watchdog.start();
        try {
            try (InputStream input = image(info); OutputStream output = process.getOutputStream()) {
                byte[] buffer = new byte[128 * 1024];
                long written = 0, lastUpdate = 0;
                final long started = android.os.SystemClock.elapsedRealtime();
                int n;
                while ((n = input.read(buffer)) != -1) {
                    checkCancelled();
                    if (n > info.size - written) throw new IOException(getString(R.string.changed));
                    output.write(buffer, 0, n);
                    written += n;
                    long now = android.os.SystemClock.elapsedRealtime();
                    if (now - lastUpdate > 150 || written == info.size) {
                        long value = written;
                        runOnUiThread(() -> {
                            progress.setProgress((int) (1000.0 * value / info.size));
                            double secs = Math.max(0.001, (android.os.SystemClock.elapsedRealtime() - started) / 1000.0);
                            double mbps = value / 1048576.0 / secs;
                            long eta = mbps > 0 ? (long) ((info.size - value) / 1048576.0 / mbps) : 0;
                            percent.setText(String.format(Locale.ROOT, "%d%%", (int) (100.0 * value / info.size)));
                            progressText.setText(getString(R.string.progress2, value / 1048576.0, info.size / 1048576.0, mbps,
                                    eta / 60, eta % 60));
                        });
                        lastUpdate = now;
                    }
                }
                if (written != info.size) throw new IOException(getString(R.string.changed));
            }
            int code = process.waitFor();
            drain.join(2000);
            drainErrors.join(2000);
            checkCancelled();
            if (code != 0) throw new IOException("su/gsi_tool (" + code + "): " + capture.text() + " " + errors.text());
        } catch (IOException e) {
            throw new IOException(e.getMessage() + "\n" + capture.text() + " " + errors.text(), e);
        } finally {
            process.destroyForcibly();
            watchdog.interrupt();
            process.getInputStream().close();
            process.getErrorStream().close();
            synchronized (processLock) { if (activeProcess == process) activeProcess = null; }
        }
    }
    private void maintenance(boolean boot) {
        cancelled = false;
        setBusy(true, false);
        worker.execute(() -> {
            try {
                command(boot ? "reboot bootloader" : "gsi_tool wipe", 120000, true).require();
                if (!boot) {
                    String status = command("gsi_tool status", 15000, true).require();
                    runOnUiThread(() -> {
                        installed = false;
                        instructions.setText("");
                        state.setText(getString(R.string.removed, status));
                    });
                }
            } catch (Exception e) { showError(e); }
            finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setBusy(false, false));
            }
        });
    }
    private Process start(String shell, boolean root, boolean cancellable) throws IOException {
        synchronized (processLock) {
            if (cancellable) checkCancelled();
            Process process = Runtime.getRuntime().exec(root
                    ? new String[]{"su", "-c", shell} : new String[]{"sh", "-c", shell});
            // Runtime.exec has separate stderr; drain both without blocking stdin.
            if (cancellable) activeProcess = process;
            return process;
        }
    }
    private Result command(String shell, long timeout, boolean root) throws IOException, InterruptedException {
        return execute(shell, timeout, root, true);
    }
    private Result commandUncancelled(String shell, long timeout) throws IOException, InterruptedException {
        return execute(shell, timeout, true, false);
    }
    private Result execute(String shell, long timeout, boolean root, boolean cancellable)
            throws IOException, InterruptedException {
        Process process = start(shell, root, cancellable);
        Capture out = new Capture(process.getInputStream());
        Capture err = new Capture(process.getErrorStream());
        Thread stdout = new Thread(out, "command-output"), stderr = new Thread(err, "command-error");
        stdout.start(); stderr.start();
        try {
            process.getOutputStream().close();
            if (!process.waitFor(timeout, TimeUnit.MILLISECONDS)) throw new IOException(shell + ": timeout");
            stdout.join(2000); stderr.join(2000);
            if (cancellable) checkCancelled();
            return new Result(process.exitValue(), out.text(), err.text());
        } finally {
            process.destroyForcibly();
            process.getInputStream().close();
            process.getErrorStream().close();
            synchronized (processLock) { if (activeProcess == process) activeProcess = null; }
        }
    }
    private static final class Result {
        final int code;
        final String output, error;
        Result(int code, String output, String error) { this.code = code; this.output = output; this.error = error; }
        String require() throws IOException {
            if (code != 0) throw new IOException("su/gsi_tool (" + code + "): " + output + " " + error);
            return output;
        }
    }
    private static final class Capture implements Runnable {
        final InputStream input;
        final ByteArrayOutputStream bytes = new ByteArrayOutputStream();
        Capture(InputStream input) { this.input = input; }
        @Override public void run() {
            byte[] buffer = new byte[4096];
            try {
                int n;
                while ((n = input.read(buffer)) != -1) {
                    synchronized (bytes) {
                        int keep = Math.min(n, 32768 - bytes.size());
                        if (keep > 0) bytes.write(buffer, 0, keep);
                    }
                }
            } catch (IOException ignored) { }
        }
        String text() {
            synchronized (bytes) { return new String(bytes.toByteArray(), StandardCharsets.UTF_8); }
        }
    }
    private void checkCancelled() {
        if (cancelled) throw new CancellationException("Cancelled");
    }
    private boolean requestCancel() {
        InputStream input;
        synchronized (processLock) {
            if (!cancellationOpen) return false;
            cancelled = true;
            if (activeProcess != null) activeProcess.destroyForcibly();
            input = activeInput;
        }
        // Closing a provider stream may itself block, so keep it off the UI thread.
        if (input != null) new Thread(() -> {
            try { input.close(); } catch (IOException ignored) { }
        }, "cancel-input").start();
        return true;
    }
    private void showError(Exception error) {
        runOnUiThread(() -> state.setText(getString(R.string.error, error.getMessage())));
    }
    @Override public void onBackPressed() {
        if (busy) Toast.makeText(this, R.string.busy_back, Toast.LENGTH_SHORT).show();
        else super.onBackPressed();
    }
    @Override public void onDestroy() {
        requestCancel();
        worker.shutdown(); // Let the installation worker finish its wipe/cleanup.
        super.onDestroy();
    }
}
