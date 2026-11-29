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
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.res.ColorStateList;
import android.view.View;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.RectF;
import android.widget.Button;
import android.widget.SeekBar;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;

import android.widget.LinearLayout;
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
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Object processLock = new Object();
    private volatile boolean cancelled, destroyed;
    private volatile Process activeProcess;
    private InputStream activeInput;
    private boolean trusted, busy, installed, allowCancel;
    private boolean cancellationOpen;
    private TextView state, details, progressText, instructions, logView, storageValue, statusChip, retryNotice;
    private final StringBuilder sessionLog = new StringBuilder();
    private boolean logUpdatePending, spaceReady;
    private TextView[] stepLabels = new TextView[4];
    private volatile int currentPhase;
    private volatile long phaseStarted;
    private volatile boolean stagedInstall;
    private Button retry, pick, install, cancel, reboot, remove;
    private PhaseBar progress;
    private long chosenGb;
    private SeekBar dataBar;
    private TextView spaceInfo, steps, percent;
    private volatile long existingDsu = 0, maxGb = 0;
    private static final int BG = 0xFF0F1115, CARD = 0xFF1B1F27, TEXT = 0xFFE8EAED, DIM = 0xFF9AA0A6, ACCENT = 0xFF4C8DFF;
    private static final long GIB = InstallPolicy.GIB;
    private static final int MIN_GB = InstallPolicy.MIN_GB;
    private PackageInfo selected;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        getWindow().setStatusBarColor(BG);
        getWindow().setNavigationBarColor(BG);
        getWindow().getDecorView().setSystemUiVisibility(0);
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setBackgroundColor(BG);
        android.widget.FrameLayout frame = new android.widget.FrameLayout(this);
        LinearLayout body = new LinearLayout(this);
        body.setOrientation(LinearLayout.VERTICAL);
        body.setPadding(dp(24), dp(24), dp(24), dp(24));
        android.widget.FrameLayout.LayoutParams content = new android.widget.FrameLayout.LayoutParams(
                Math.min(getResources().getDisplayMetrics().widthPixels, dp(960)), -2, android.view.Gravity.TOP | android.view.Gravity.CENTER_HORIZONTAL);
        frame.addView(body, content);
        frame.setOnApplyWindowInsetsListener((v, insets) -> {
            android.graphics.Insets bars = insets.getInsets(
                    android.view.WindowInsets.Type.systemBars() | android.view.WindowInsets.Type.displayCutout());
            v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return insets;
        });
        // Reflow the centered column when the tablet rotates (activity owns config changes).
        frame.addOnLayoutChangeListener((v,l,t,r,b,ol,ot,or,ob) -> {
            int width = Math.min(r-l-frame.getPaddingLeft()-frame.getPaddingRight(), dp(960));
            if (body.getLayoutParams().width != width) {
                body.getLayoutParams().width = width;
                body.requestLayout();
            }
        });
        scroll.addView(frame);
        setContentView(scroll);
        LinearLayout topBar = new LinearLayout(this);
        topBar.setGravity(android.view.Gravity.CENTER_VERTICAL);
        body.addView(topBar, new LinearLayout.LayoutParams(-1, -2));
        TextView appTitle = label(topBar, "HakiOS Installer");
        appTitle.setTextSize(24);
        appTitle.setTypeface(Typeface.DEFAULT_BOLD);
        appTitle.setLayoutParams(new LinearLayout.LayoutParams(0, -2, 1));
        statusChip = label(topBar, "Checking…");
        statusChip.setLayoutParams(new LinearLayout.LayoutParams(-2, -2));
        statusChip.setMaxWidth(dp(240));
        statusChip.setTextSize(13);
        statusChip.setPadding(dp(16), dp(8), dp(16), dp(8));
        statusChip.setBackground(shape(0xFF243044, 16, 0));
        label(body, "iPadOS for Xiaomi Pad 5 · DSU installation").setTextColor(DIM);
        state = label(body, getString(R.string.checking));
        retry = button(body, R.string.retry, this::checkRoot);

        LinearLayout imageCard = card(body, 0, "Image", "Choose and validate your system image");
        label(imageCard, getString(R.string.formats)).setTextColor(DIM);
        pick = button(imageCard, R.string.pick, () -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, PICK);
        });
        details = label(imageCard, "No image selected");

        LinearLayout storageCard = card(body, 1, "Storage", "Space for iPadOS apps, photos and data");
        spaceInfo = label(storageCard, getString(R.string.space_unknown));
        spaceInfo.setTextColor(DIM);
        storageValue = label(storageCard, "— GB");
        storageValue.setTextSize(28);
        storageValue.setTypeface(Typeface.DEFAULT_BOLD);
        dataBar = new SeekBar(this);
        dataBar.setMax(0);
        dataBar.setProgressTintList(ColorStateList.valueOf(ACCENT));
        dataBar.setThumbTintList(ColorStateList.valueOf(ACCENT));
        storageCard.addView(dataBar, new LinearLayout.LayoutParams(-1, dp(48)));
        label(storageCard, "Android may grant less; the installer adapts. GB here means GiB (1,073,741,824 bytes).").setTextColor(DIM);
        dataBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int value, boolean user) {
                if (user) setChosen(value + MIN_GB);
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) { }
        });

        LinearLayout installCard = card(body, 2, "Install", "Replace the existing DSU after confirmation");
        install = button(installCard, R.string.install, () -> confirm(R.string.install_confirm, this::startInstall));
        steps = label(installCard, "Ready when your image and storage are valid");
        percent = label(installCard, "—");
        percent.setTextSize(40);
        percent.setTypeface(Typeface.DEFAULT_BOLD);
        percent.setTextColor(ACCENT);
        progress = new PhaseBar();
        installCard.addView(progress, new LinearLayout.LayoutParams(-1, dp(16)));
        progressText = label(installCard, "0 bytes · speed — · ETA —");
        progressText.setTextColor(DIM);
        retryNotice = label(installCard, "");
        retryNotice.setTextColor(0xFFFFCE85);
        retryNotice.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        cancel = button(installCard, R.string.cancel, () -> {
            if (requestCancel()) {
                cancel.setEnabled(false);
                state.setText(R.string.cancelling);
            }
        });

        LinearLayout doneCard = card(body, 3, "Done", "Boot your installed image");
        instructions = label(doneCard, getString(R.string.instructions));
        instructions.setTextColor(DIM);
        TextView bootCommand = label(doneCard, "fastboot boot hakios.img");
        bootCommand.setTypeface(Typeface.MONOSPACE);
        bootCommand.setTextColor(ACCENT);
        reboot = button(doneCard, R.string.reboot, () -> confirm(R.string.reboot_confirm, () -> maintenance(true)));
        remove = button(doneCard, R.string.remove, () -> confirm(R.string.remove_confirm, () -> maintenance(false)));

        LinearLayout logs = new LinearLayout(this);
        logs.setOrientation(LinearLayout.VERTICAL);
        body.addView(logs);
        Button toggle = button(logs, R.string.show_details, () -> { });
        LinearLayout panel = new LinearLayout(this);
        panel.setOrientation(LinearLayout.VERTICAL);
        panel.setVisibility(View.GONE);
        logs.addView(panel);
        toggle.setOnClickListener(v -> {
            boolean show = panel.getVisibility() != View.VISIBLE;
            panel.setVisibility(show ? View.VISIBLE : View.GONE);
            toggle.setText(show ? R.string.hide_details : R.string.show_details);
        });
        button(panel, R.string.copy_log, () -> {
            ClipboardManager clipboard = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
            synchronized (sessionLog) { clipboard.setPrimaryClip(ClipData.newPlainText("HakiOS installer log", sessionLog.toString())); }
            Toast.makeText(this, "Details copied", Toast.LENGTH_SHORT).show();
        });
        ScrollView logScroll = new ScrollView(this);
        panel.addView(logScroll, new LinearLayout.LayoutParams(-1, dp(240)));
        logView = new TextView(this);
        logView.setTextColor(DIM);
        logView.setTextSize(12);
        logView.setTypeface(Typeface.MONOSPACE);
        logView.setTextIsSelectable(true);
        logView.setPadding(dp(8), dp(8), dp(8), dp(8));
        logScroll.addView(logView);
        checkRoot();
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private GradientDrawable shape(int color, int radius, int border) {
        GradientDrawable drawable = new GradientDrawable();
        drawable.setColor(color);
        drawable.setCornerRadius(dp(radius));
        if (border != 0) drawable.setStroke(dp(1), border);
        return drawable;
    }
    private LinearLayout card(LinearLayout body, int index, String title, String subtitle) {
        LinearLayout card = new LinearLayout(this);
        card.setOrientation(LinearLayout.VERTICAL);
        card.setPadding(dp(24), dp(16), dp(24), dp(24));
        card.setBackground(shape(CARD, 16, 0xFF2D3441));
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, -2);
        lp.topMargin = dp(16);
        body.addView(card, lp);
        stepLabels[index] = label(card, (index + 1) + "   " + title);
        stepLabels[index].setTextSize(20);
        stepLabels[index].setTypeface(Typeface.DEFAULT_BOLD);
        label(card, subtitle).setTextColor(DIM);
        return card;
    }
    private TextView label(LinearLayout body, String value) {
        TextView view = new TextView(this);
        view.setTextSize(15);
        view.setTextColor(TEXT);
        view.setText(value);
        view.setTextIsSelectable(true);
        view.setPadding(0, dp(8), 0, dp(8));
        body.addView(view, new LinearLayout.LayoutParams(-1, -2));
        return view;
    }
    private Button button(LinearLayout body, int text, Runnable action) {
        Button view = new Button(this);
        view.setText(text);
        view.setTextSize(14);
        view.setAllCaps(false);
        view.setMinHeight(dp(48));
        view.setPadding(dp(16), dp(8), dp(16), dp(8));
        boolean primary = text == R.string.install;
        int disabled = 0xFF535D6B;
        view.setTextColor(new ColorStateList(new int[][] { new int[]{-android.R.attr.state_enabled}, new int[]{} },
                new int[]{disabled, primary ? BG : TEXT}));
        android.graphics.drawable.StateListDrawable states = new android.graphics.drawable.StateListDrawable();
        states.addState(new int[]{-android.R.attr.state_enabled}, shape(0xFF202630, 12, 0xFF333B48));
        states.addState(new int[]{android.R.attr.state_pressed}, shape(0xFF38598B, 12, ACCENT));
        states.addState(new int[]{}, shape(primary ? ACCENT : CARD, 12, primary ? 0 : 0xFF586579));
        view.setBackground(states);
        view.setOnClickListener(v -> action.run());
        LinearLayout.LayoutParams lp = new LinearLayout.LayoutParams(-1, dp(48));
        lp.topMargin = dp(8);
        body.addView(view, lp);
        return view;
    }
    private void setChosen(long gb) {
        chosenGb = gb;
        storageValue.setText(gb >= MIN_GB ? gb + " GB" : "Insufficient storage");
    }
    /** Rounded, genuinely indeterminate until gsid supplies allocation progress. */
    private final class PhaseBar extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private int value;
        private boolean pending;
        PhaseBar() { super(MainActivity.this); setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES); }
        void update(int progress, boolean indeterminate) {
            value = progress; pending = indeterminate;
            setContentDescription(indeterminate ? "Progress pending" : (progress / 10) + " percent");
            invalidate();
        }
        @Override protected void onDraw(Canvas canvas) {
            float radius = getHeight() / 2f;
            paint.setColor(0xFF303B4D);
            canvas.drawRoundRect(0, 0, getWidth(), getHeight(), radius, radius, paint);
            canvas.save();
            android.graphics.Path clip = new android.graphics.Path();
            clip.addRoundRect(new RectF(0, 0, getWidth(), getHeight()), radius, radius, android.graphics.Path.Direction.CW);
            canvas.clipPath(clip);
            paint.setColor(ACCENT);
            if (pending) {
                float x = ((android.os.SystemClock.uptimeMillis() % 1600) / 1600f) * getWidth() * 1.4f - getWidth() * .4f;
                canvas.drawRoundRect(x, 0, x + getWidth() * .4f, getHeight(), radius, radius, paint);
                postInvalidateDelayed(32);
            } else canvas.drawRoundRect(0, 0, getWidth() * value / 1000f, getHeight(), radius, radius, paint);
            canvas.restore();
        }
    }
    private void confirm(int message, Runnable action) {
        new AlertDialog.Builder(this).setMessage(message)
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(R.string.yes, (d, w) -> action.run()).show();
    }
    private void controls() {
        retry.setEnabled(!busy);
        retry.setVisibility(trusted ? View.GONE : View.VISIBLE);
        dataBar.setEnabled(trusted && !busy && spaceReady && maxGb >= MIN_GB);
        pick.setEnabled(trusted && !busy);
        install.setEnabled(trusted && !busy && selected != null && spaceReady && chosenGb >= MIN_GB && chosenGb <= maxGb);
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
        statusChip.setText("Checking root and device…");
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
                Result dsu = command("gsi_tool status", 15000, true);
                boolean present = dsu.code == 0 && InstallPolicy.isInstalled(dsu.output);
                runOnUiThread(() -> {
                    trusted = true;
                    installed = present;
                    statusChip.setText("Root ✓  /  Device: nabu ✓");
                    state.setText(R.string.ready);
                    refreshSpace();
                });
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
        stepLabels[0].setText("1   Image · validating");
        stepLabels[1].setText("2   Storage");
        spaceReady = false;
        details.setText("Validating image…");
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
                    details.setText(getString(R.string.details, info.name, info.version, info.size) + "\n✓ Validated · exact decoded size, 4096-byte aligned");
                    stepLabels[0].setText("✓   Image");
                    refreshSpace();
                    state.setText(R.string.ready);
                });
            } catch (CancellationException e) {
                runOnUiThread(() -> {
                    state.setText("Image validation cancelled. Existing DSU unchanged.");
                    details.setText("No validated image selected");
                    stepLabels[0].setText("1   Image");
                });
            } catch (Exception e) {
                showError(e);
                runOnUiThread(() -> {
                    details.setText("✕ Image validation failed. Select another image.");
                    stepLabels[0].setText("1   Image · invalid");
                });
            }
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
        if (info.size <= 0 || info.size % 4096 != 0)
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

    private static final String WIPE = "gsi_tool cancel >/dev/null 2>&1; gsi_tool wipe";

    private void startInstall() {
        if (!trusted || busy || selected == null || !spaceReady || chosenGb < MIN_GB || chosenGb > maxGb) return;
        PackageInfo info = selected;
        final long requestedGb = chosenGb;
        cancelled = false;
        retryNotice.setText("");
        state.setText(R.string.installing);
        allowCancel = true;
        synchronized (processLock) { cancellationOpen = true; }
        setBusy(true, true);
        worker.execute(() -> {
            boolean touchedDsu = false;
            boolean complete = false;
            try {
                // Reopen the source and check that at least the minimum fits BEFORE removing the old DSU.
                try (InputStream source = image(info)) {
                    if (source.read() == -1) throw new IOException(getString(R.string.changed));
                }
                long free = new StatFs("/data").getAvailableBytes();
                final long reserve = androidReserve();
                if (InstallPolicy.maxUserdata(free, existingDsu, info.size, reserve, false) < MIN_GB)
                    throw new IOException(getString(R.string.no_space));
                checkCancelled();
                phase(0, "Removing old image", true);
                touchedDsu = true; // A failed/interrupted wipe may already have removed part of it.
                installed = false;
                command(WIPE, 120000, true).require();
                long granted = Math.min(requestedGb, InstallPolicy.maxUserdata(
                        new StatFs("/data").getAvailableBytes(), 0, info.size, reserve, false));
                if (granted < MIN_GB) throw new IOException(getString(R.string.no_space));
                boolean useFile = false;
                while (true) {
                    checkCancelled();
                    phase(1, "Allocating " + granted + " GB", true);
                    String installCommand = InstallPolicy.command(info.size, granted, false, TEMP);
                    stagedInstall = useFile;
                    Result result = useFile
                            ? command(InstallPolicy.command(info.size, granted, true, TEMP), 7200000, true)
                            : pipe(info, installCommand, true);
                    if (result.code == 0) break;
                    // Both output drains have reached EOF before this decision, including broken-pipe cases.
                    if (!result.sourceFailure && InstallPolicy.spaceRefusal(result.allOutput())) {
                        long next = InstallPolicy.smaller(granted);
                        if (next == 0) throw new IOException("Android refused DSU allocation at " + granted
                                + " GB. " + InstallPolicy.failureSummary(result.allOutput()));
                        command(WIPE, 120000, true).require();
                        String message = "Android could not allocate " + granted + " GB. Retrying with " + next + " GB…";
                        log(message + "\n");
                        runOnUiThread(() -> retryNotice.setText(message));
                        granted = next;
                        continue;
                    }
                    result.logFailure();
                    if (useFile || result.sourceFailure) {
                        result.require();
                        throw new IOException(result.allOutput());
                    }
                    // Non-allocation direct-stream failure: retry once through a freshly staged file.
                    checkCancelled();
                    command(WIPE, 120000, true).require();
                    command("rm -f " + TEMP, 15000, true).require();
                    granted = Math.min(granted, InstallPolicy.maxUserdata(
                            new StatFs("/data").getAvailableBytes(), 0, info.size, reserve, true));
                    if (granted < MIN_GB) throw new IOException(getString(R.string.no_fallback_space));
                    runOnUiThread(() -> retryNotice.setText(R.string.fallback));
                    phase(4, "Preparing temporary image", false);
                    pipe(info, "umask 077; cat > " + TEMP, false).require();
                    useFile = true;
                }
                checkCancelled();
                phase(3, "Finishing", true);
                command("rm -f " + TEMP, 15000, true).require();
                command("gsi_tool disable", 30000, true).require();
                String finalStatus = command("gsi_tool status", 15000, true).require();
                if (!InstallPolicy.isInstalled(finalStatus))
                    throw new IOException("gsid did not confirm an installed image: " + finalStatus);
                synchronized (processLock) {
                    checkCancelled();
                    cancellationOpen = false;
                }
                complete = true;
                final long actualGb = granted;
                runOnUiThread(() -> {
                    installed = true;
                    setChosen(actualGb);
                    dataBar.setProgress((int) actualGb - MIN_GB);
                    retryNotice.setText("");
                    stepLabels[2].setText("✓   Install");
                    stepLabels[3].setText("✓   Done");
                    steps.setText("Installation complete · " + actualGb + " GB for iPadOS");
                    progress.update(1000, false);
                    percent.setText("100%");
                    progressText.setText(String.format(Locale.ROOT, "%,d / %,d bytes · complete", info.size, info.size));
                    state.setText(getString(R.string.done, finalStatus));
                    instructions.setText(R.string.instructions);
                });
            } catch (Exception failure) {
                currentPhase = 0;
                stagedInstall = false;
                String cleanup = "";
                if (touchedDsu) {
                    try { commandUncancelled(WIPE, 120000).require(); }
                    catch (Exception e) { cleanup += "\nDSU cleanup failed: " + e.getMessage(); }
                    try { commandUncancelled("rm -f " + TEMP, 15000).require(); }
                    catch (Exception e) { cleanup += "\nTemporary file cleanup failed: " + e.getMessage(); }
                }
                String outcome = touchedDsu
                        ? "The previous DSU was removed or partially removed. "
                            + (cleanup.isEmpty() ? "No replacement is installed. Partial DSU and temporary image cleaned up."
                            : "No working replacement was confirmed. Cleanup is incomplete; use Remove iPadOS before retrying or booting.")
                        : "The existing DSU was not removed.";
                String message = (cancelled ? "Installation cancelled. " : "Installation failed: " + failure.getMessage() + "\n")
                        + outcome + cleanup;
                log(message + "\n");
                runOnUiThread(() -> {
                    state.setText(message);
                    instructions.setText(outcome);
                    stepLabels[2].setText(cancelled ? "3   Install · cancelled" : "3   Install · failed");
                    stepLabels[3].setText("4   Done");
                    retryNotice.setText("");
                    steps.setText(cancelled ? "Cancelled" : "Installation failed");
                    progress.update(0, false);
                    percent.setText("—");
                    progressText.setText("Installation stopped");
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
                final boolean success = complete;
                runOnUiThread(() -> {
                    setBusy(false, false);
                    if (!success) refreshSpace();
                });
            }
        });
    }

    private void refreshSpace() {
        if (!trusted || destroyed) return;
        spaceReady = false;
        controls();
        final PackageInfo info = selected;
        worker.execute(() -> {
            try {
                Result usage = commandUncancelled("du -sk /data/gsi/dsu 2>/dev/null", 15000);
                long existing = usage.code == 0 ? Long.parseLong(usage.output.trim().split("\\s+")[0]) * 1024 : 0;
                long free = new StatFs("/data").getAvailableBytes();
                long image = info != null ? info.size : 0;
                long reserve = androidReserve();
                long max = InstallPolicy.maxUserdata(free, existing, image, reserve, false);
                runOnUiThread(() -> {
                    if (selected != info) return;
                    existingDsu = existing;
                    maxGb = max;
                    spaceReady = true;
                    stepLabels[1].setText(max >= MIN_GB && info != null ? "✓   Storage" : "2   Storage");
                    spaceInfo.setText(getString(R.string.space_info, free / (double) GIB, existing / (double) GIB,
                            image / (double) GIB, reserve / (double) GIB, max));
                    dataBar.setMax((int) Math.max(0, max - MIN_GB));
                    dataBar.setProgress((int) Math.max(0, max - MIN_GB));
                    setChosen(max);
                    controls();
                });
            } catch (Exception error) { showError(error); }
        });
    }
    private void phase(int phase, String name, boolean pending) {
        currentPhase = phase;
        phaseStarted = android.os.SystemClock.elapsedRealtime();
        log("Phase: " + name + "\n");
        runOnUiThread(() -> {
            stepLabels[2].setText("3   Install · in progress");
            stepLabels[3].setText("4   Done");
            steps.setText(name);
            progress.update(0, pending);
            percent.setText(pending ? "—" : "0%");
            progressText.setText(pending ? "Waiting for gsid · speed — · ETA —" : "0 bytes · speed — · ETA —");
        });
    }
    private void transferProgress(long bytes, long total, long started) {
        long elapsed = Math.max(1, android.os.SystemClock.elapsedRealtime() - started);
        double rate = bytes * 1000.0 / elapsed;
        long eta = rate > 0 ? (long) ((total - bytes) / rate) : -1;
        runOnUiThread(() -> {
            progress.update((int) (1000.0 * bytes / total), false);
            percent.setText(String.format(Locale.ROOT, "%d%%", (int) (100.0 * bytes / total)));
            progressText.setText(String.format(Locale.ROOT, "%,d / %,d bytes · %.1f MB/s · ETA %s", bytes, total,
                    rate / 1_000_000.0, eta < 0 ? "—" : String.format(Locale.ROOT, "%d:%02d", eta / 60, eta % 60)));
        });
    }
    private void outputLine(String line) {
        line = InstallPolicy.cleanOutput(line);
        log(line + "\n");
        int allocation = InstallPolicy.allocationPercent(line);
        if (allocation >= 0 && currentPhase == 1) {
            runOnUiThread(() -> {
                progress.update(allocation * 10, false);
                percent.setText(allocation + "%");
                progressText.setText("Userdata allocation · " + allocation + "% · speed — · ETA —");
            });
        }
        if (stagedInstall && allocation == 100 && currentPhase == 1)
            phase(2, "Writing system image", true);
        int writing = InstallPolicy.systemPercent(line);
        if (stagedInstall && writing >= 0 && (currentPhase == 1 || currentPhase == 2)) {
            if (currentPhase != 2) phase(2, "Writing system image", false);
            PackageInfo info = selected;
            if (info != null) transferProgress((info.size / 100) * writing + (info.size % 100) * writing / 100, info.size, phaseStarted);
        }
    }
    private long androidReserve() throws IOException, InterruptedException {
        String bytes = commandUncancelled("case $(getprop ro.virtual_ab.enabled) in "
                + "1|true) name=$(getprop ro.boot.super_partition); "
                + "blockdev --getsize64 /dev/block/by-name/\"${name:-super}\" ;; *) echo 0 ;; esac",
                15000).require().trim();
        try {
            long size = Long.parseLong(bytes);
            if (size < 0) throw new NumberFormatException(bytes);
            return Math.max(InstallPolicy.ANDROID_MARGIN, size);
        } catch (NumberFormatException e) {
            throw new IOException("Could not read Android's DSU storage reserve", e);
        }
    }
    private Result pipe(PackageInfo info, String shell, boolean installing) throws IOException, InterruptedException {
        checkCancelled();
        Process process = start(shell, true, true);
        ProcessOutput capture = new ProcessOutput(process.getInputStream(), this::outputLine);
        ProcessOutput errors = new ProcessOutput(process.getErrorStream(), this::outputLine);
        Thread drain = new Thread(capture, "su-output");
        Thread drainErrors = new Thread(errors, "su-errors");
        drain.start(); drainErrors.start();
        final boolean[] timedOut = {false};
        Thread watchdog = new Thread(() -> {
            try {
                if (!process.waitFor(2, TimeUnit.HOURS)) {
                    synchronized (timedOut) { timedOut[0] = true; }
                    process.destroyForcibly();
                }
            } catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
        }, "install-timeout");
        watchdog.start();
        IOException writeFailure = null;
        boolean sourceFailure = false;
        try {
            try {
                InputStream source;
                try { source = image(info); }
                catch (IOException e) { sourceFailure = true; throw e; }
                try (InputStream input = source; OutputStream output = process.getOutputStream()) {
                    byte[] buffer = new byte[128 * 1024];
                    long written = 0, lastUpdate = 0, started = 0;
                    while (true) {
                        checkCancelled();
                        int n;
                        try { n = input.read(buffer); }
                        catch (IOException e) { sourceFailure = true; throw e; }
                        if (n == -1) break;
                        if (n > info.size - written) { sourceFailure = true; throw new IOException(getString(R.string.changed)); }
                        output.write(buffer, 0, n);
                        if (started == 0) {
                            started = android.os.SystemClock.elapsedRealtime();
                            if (installing) phase(2, "Writing system image", false);
                        }
                        written += n;
                        long now = android.os.SystemClock.elapsedRealtime();
                        if (now - lastUpdate > 150 || written == info.size) {
                            transferProgress(written, info.size, started);
                            lastUpdate = now;
                        }
                    }
                    if (written != info.size) { sourceFailure = true; throw new IOException(getString(R.string.changed)); }
                }
            } catch (IOException e) {
                // A broken pipe means gsi_tool may have refused allocation. Wait and inspect ALL output.
                writeFailure = e;
                if (sourceFailure) process.destroyForcibly();
            } finally {
                try { process.getOutputStream().close(); } catch (IOException ignored) { }
            }
            int code = process.waitFor();
            drain.join(); drainErrors.join();
            checkCancelled();
            synchronized (timedOut) {
                if (timedOut[0]) throw new IOException("gsi_tool timed out after two hours");
            }
            String note = writeFailure == null ? "" : (sourceFailure ? "Image read/size failure: "
                    : "gsi_tool exited early while streaming: ") + writeFailure.getMessage();
            return new Result(writeFailure != null && code == 0 ? -1 : code, capture.text(), errors.text() + "\n" + note, sourceFailure);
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
                command(boot ? "reboot bootloader" : WIPE + "; cleanup_rc=$?; rm -f " + TEMP + "; temp_rc=$?; [ \"$cleanup_rc\" -eq 0 ] && [ \"$temp_rc\" -eq 0 ]", 120000, true).require();
                if (!boot) {
                    String status = command("gsi_tool status", 15000, true).require();
                    runOnUiThread(() -> {
                        installed = false;
                        stepLabels[2].setText("3   Install");
                        stepLabels[3].setText("4   Done");
                        progress.update(0, false);
                        percent.setText("—");
                        steps.setText("DSU removed");
                        instructions.setText(R.string.instructions);
                        refreshSpace();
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
            log((root ? "# " : "$ ") + shell + "\n");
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
        ProcessOutput out = new ProcessOutput(process.getInputStream(), this::outputLine);
        ProcessOutput err = new ProcessOutput(process.getErrorStream(), this::outputLine);
        Thread stdout = new Thread(out, "command-output"), stderr = new Thread(err, "command-error");
        stdout.start(); stderr.start();
        try {
            process.getOutputStream().close();
            if (!process.waitFor(timeout, TimeUnit.MILLISECONDS)) throw new IOException(shell + ": timeout");
            stdout.join(); stderr.join();
            if (cancellable) checkCancelled();
            return new Result(process.exitValue(), out.text(), err.text());
        } finally {
            process.destroyForcibly();
            process.getInputStream().close();
            process.getErrorStream().close();
            synchronized (processLock) { if (activeProcess == process) activeProcess = null; }
        }
    }
    private final class Result {
        final int code;
        final String output, error;
        final boolean sourceFailure;
        Result(int code, String output, String error) { this(code, output, error, false); }
        Result(int code, String output, String error, boolean sourceFailure) {
            this.code = code; this.output = output; this.error = error; this.sourceFailure = sourceFailure;
        }
        String allOutput() { return output + "\n" + error; }
        void logFailure() { log("Command exited with status " + code + "\n" + allOutput() + "\n"); }
        String require() throws IOException {
            if (code != 0) { logFailure(); throw new IOException("su/gsi_tool (" + code + "): " + InstallPolicy.failureSummary(allOutput())); }
            return output;
        }
    }
    private void log(String text) {
        synchronized (sessionLog) {
            sessionLog.append(text);
            if (logUpdatePending) return;
            logUpdatePending = true;
        }
        // Batch rapidly arriving gsid progress lines; retain the full copyable session log.
        getWindow().getDecorView().postDelayed(() -> {
            synchronized (sessionLog) {
                int start = Math.max(0, sessionLog.length() - 48000);
                logView.setText((start > 0 ? "Earlier output available with Copy details.\n" : "") + sessionLog.substring(start));
                logUpdatePending = false;
            }
        }, 200);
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
        log("Error: " + error.getMessage() + "\n");
        runOnUiThread(() -> {
            state.setText(getString(R.string.error, error.getMessage()));
            if (!trusted) statusChip.setText("Root / device check failed");
        });
    }
    @Override public void onBackPressed() {
        if (busy) Toast.makeText(this, R.string.busy_back, Toast.LENGTH_SHORT).show();
        else super.onBackPressed();
    }
    @Override public void onDestroy() {
        destroyed = true;
        requestCancel();
        worker.shutdown(); // Let the installation worker finish its wipe/cleanup.
        super.onDestroy();
    }
}
