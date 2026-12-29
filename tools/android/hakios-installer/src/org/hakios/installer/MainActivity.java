package org.hakios.installer;

import android.app.Activity;
import android.app.AlertDialog;
import android.content.ClipData;
import android.content.ClipboardManager;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.content.res.Configuration;
import android.database.Cursor;
import android.graphics.Color;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.RippleDrawable;
import android.net.Uri;
import android.os.Bundle;
import android.os.StatFs;
import android.os.SystemClock;
import android.provider.OpenableColumns;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowManager;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import android.widget.Toast;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.StandardCopyOption;
import java.util.Arrays;
import java.util.Locale;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class MainActivity extends Activity {
    private static final int PICK_PACKAGE = 1, PICK_BOOT = 2;
    private static final String TEMP = "/data/local/tmp/hakios.img";
    private static final String TEMP_GPT = "/data/local/tmp/hakios-gpt.bin";
    private static final String WIPE = "gsi_tool cancel >/dev/null 2>&1; gsi_tool wipe";
    private static final long GIB = InstallPolicy.GIB;
    private static final int MIN_GB = InstallPolicy.MIN_GB;

    private enum Job { IDLE, CHECK, READ, INSTALL, UPDATE, START, REMOVE, FASTBOOT }
    private enum Tone { PLAIN, GOOD, BAD }

    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final StringBuilder journal = new StringBuilder();
    private final Shell shell = new Shell(this::outputLine, this::log);
    private volatile boolean destroyed, staged;
    private volatile int phase;
    private volatile long phaseStarted;

    private Job job = Job.CHECK;
    private boolean trusted, installed, broken, spaceReady;
    private String deviceProblem = "", notice = "", noticeDetail = "";
    private Tone tone = Tone.PLAIN;
    private HakiosPackage selected;
    private Uri pendingPackage;
    private long preferredGb = InstallPolicy.DEFAULT_USERDATA_GIB, chosenGb, maxGb;
    private long total, free, existing, installedSystem, installedData;
    private String phaseName = "", phaseDetail = "";
    private int permille = -1;

    private boolean dark, wide;
    private int page, raised, line, ink, second, muted, action, actionInk, red;
    private LinearLayout root, panel, rows;
    private SplitView tablet;
    private ScrollView panelScroll;
    private TextView device, title, body, amount, less, more, percent, detail, primary, secondary, message, messageDetail;
    private LinearLayout sizer;
    private ProgressBar bar;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (saved != null) preferredGb = saved.getLong("preferredGb", preferredGb);
        palette();
        getWindow().setDecorFitsSystemWindows(false);
        getWindow().setStatusBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarColor(Color.TRANSPARENT);
        getWindow().setNavigationBarContrastEnforced(false);
        build();
        checkTablet();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        state.putLong("preferredGb", preferredGb);
        super.onSaveInstanceState(state);
    }

    @Override public void onConfigurationChanged(Configuration now) {
        super.onConfigurationChanged(now);
        palette();
        build();
        render();
    }

    private void palette() {
        dark = (getResources().getConfiguration().uiMode & Configuration.UI_MODE_NIGHT_MASK) == Configuration.UI_MODE_NIGHT_YES;
        page = dark ? 0xFF141415 : 0xFFF6F6F7;
        raised = dark ? 0xFF232325 : 0xFFE9E9EB;
        line = dark ? 0x17EDEDED : 0x171A1A1C;
        ink = dark ? 0xFFEDEDED : 0xFF1A1A1C;
        second = dark ? 0xFFA1A1A6 : 0xFF5A5A60;
        muted = dark ? 0xFF8A8A90 : 0xFF6A6A70;
        action = ink;
        actionInk = dark ? 0xFF141415 : 0xFFFFFFFF;
        red = dark ? 0xFFF0918A : 0xFFB3261E;
        int bars = android.view.WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | android.view.WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS;
        getWindow().getDecorView().getWindowInsetsController().setSystemBarsAppearance(dark ? 0 : bars, bars);
    }

    private void build() {
        float density = getResources().getDisplayMetrics().density;
        Configuration now = getResources().getConfiguration();
        wide = now.screenWidthDp >= 720 && now.screenWidthDp > now.screenHeightDp;
        root = new LinearLayout(this);
        root.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        root.setBackgroundColor(page);
        root.setOnApplyWindowInsetsListener((v, insets) -> {
            android.graphics.Insets bars = insets.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout());
            v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return WindowInsets.CONSUMED;
        });
        int edge = dp(wide ? 40 : now.screenWidthDp >= 600 ? 32 : 20);

        tablet = new SplitView(this, dark);
        tablet.onChange(gb -> { preferredGb = gb; chosenGb = gb; render(); });
        FrameLayout stage = new FrameLayout(this);
        stage.setPadding(edge, dp(24), wide ? 0 : edge, dp(24));
        stage.addView(tablet, new FrameLayout.LayoutParams(-1, -1));
        if (wide) root.addView(stage, new LinearLayout.LayoutParams(0, -1, 1));
        else root.addView(stage, new LinearLayout.LayoutParams(-1,
                (int) Math.min(now.screenHeightDp * density * .42f, now.screenWidthDp * density * .70f)));

        panelScroll = new ScrollView(this);
        panelScroll.setFillViewport(true);
        panelScroll.setClipToPadding(false);
        root.addView(panelScroll, wide ? new LinearLayout.LayoutParams(0, -1, 1) : new LinearLayout.LayoutParams(-1, 0, 1));
        FrameLayout center = new FrameLayout(this);
        panelScroll.addView(center, new ScrollView.LayoutParams(-1, -2));
        panel = column();
        int available = dp(now.screenWidthDp) / (wide ? 2 : 1) - 2 * edge;
        FrameLayout.LayoutParams place = new FrameLayout.LayoutParams(Math.min(available, dp(wide ? 440 : 560)), -2,
                wide ? Gravity.CENTER : Gravity.TOP | Gravity.CENTER_HORIZONTAL);
        place.topMargin = place.bottomMargin = dp(wide ? 32 : 8);
        center.addView(panel, place);

        device = text(panel, 14, muted, 0);
        title = text(panel, wide ? 32 : 28, ink, 12);
        title.setTypeface(medium());
        title.setAccessibilityHeading(true);
        body = text(panel, 16, second, 8);
        body.setLineSpacing(dp(4), 1);

        sizer = new LinearLayout(this);
        sizer.setGravity(Gravity.CENTER_VERTICAL);
        panel.addView(sizer, full(24));
        less = step("\u2212", R.string.less, -1);
        amount = new TextView(this);
        amount.setTextSize(32);
        amount.setTypeface(medium());
        amount.setTextColor(ink);
        amount.setGravity(Gravity.CENTER);
        amount.setFontFeatureSettings("tnum");
        sizer.addView(amount, new LinearLayout.LayoutParams(0, -2, 1));
        more = step("+", R.string.more, 1);

        percent = text(panel, 56, ink, 20);
        percent.setTypeface(medium());
        percent.setFontFeatureSettings("tnum");
        bar = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
        bar.setMax(1000);
        bar.setProgressTintList(ColorStateList.valueOf(ink));
        bar.setIndeterminateTintList(ColorStateList.valueOf(ink));
        bar.setProgressBackgroundTintList(ColorStateList.valueOf(second));
        panel.addView(bar, full(12));
        detail = text(panel, 14, second, 8);
        detail.setFontFeatureSettings("tnum");

        message = text(panel, 16, ink, 20);
        message.setTypeface(medium());
        message.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        messageDetail = text(panel, 14, second, 4);
        messageDetail.setTextIsSelectable(true);

        primary = button(true);
        panel.addView(primary, full(28));
        secondary = button(false);
        panel.addView(secondary, full(8));
        rows = column();
        panel.addView(rows, full(28));
        setContentView(root);
    }

    private void render() {
        if (destroyed) return;
        boolean busy = job != Job.IDLE, working = job == Job.INSTALL || job == Job.UPDATE;
        boolean choosing = trusted && selected != null && !installed && !broken && !working && spaceReady && maxGb >= MIN_GB;
        device.setText(trusted ? R.string.device_ready : R.string.app_name);

        rows.removeAllViews();
        primary.setVisibility(View.GONE);
        secondary.setVisibility(View.GONE);
        sizer.setVisibility(choosing ? View.VISIBLE : View.GONE);
        percent.setVisibility(working && permille >= 0 ? View.VISIBLE : View.GONE);
        bar.setVisibility(working || job == Job.CHECK || job == Job.READ || job == Job.START || job == Job.REMOVE ? View.VISIBLE : View.GONE);
        bar.setIndeterminate(!working || permille < 0);
        if (permille >= 0) {
            bar.setProgress(permille);
            percent.setText(getString(R.string.percent, permille / 10));
        }
        show(detail, working ? phaseDetail : "");
        show(message, busy ? "" : notice);
        message.setTextColor(tone == Tone.BAD ? red : ink);
        show(messageDetail, busy ? "" : noticeDetail);

        if (job == Job.CHECK) page(R.string.checking_title, R.string.checking_body);
        else if (!trusted) {
            title.setText(R.string.locked_title);
            show(body, deviceProblem);
            primary(R.string.retry, this::checkTablet);
        } else if (job == Job.READ) {
            page(R.string.reading_title, R.string.reading_body);
            cancelButton();
        } else if (working) {
            title.setText(job == Job.INSTALL ? R.string.installing_title : R.string.updating_title);
            show(body, phaseName);
            cancelButton();
        } else if (job == Job.START) page(R.string.starting_title, R.string.starting_body);
        else if (job == Job.REMOVE) page(R.string.removing_title, 0);
        else if (job == Job.FASTBOOT) page(R.string.fastboot_title, 0);
        else if (broken) {
            page(R.string.broken_title, R.string.broken_body);
            primary(R.string.clean_up, () -> maintenance(false));
        } else if (installed && selected == null) {
            Runnable toFastboot = () ->
                    confirm(R.string.fastboot_row, getString(R.string.fastboot_confirm), R.string.restart, false, () -> maintenance(true));
            page(R.string.ready_title, InstallPolicy.SLOT_START ? R.string.ready_body : R.string.ready_body_pc);
            if (InstallPolicy.SLOT_START) primary(R.string.start, this::askStart);
            else primary(R.string.fastboot_row, toFastboot);
            row(R.string.update_row, R.string.update_row_body, this::pickPackage);
            if (InstallPolicy.SLOT_START) row(R.string.fastboot_row, R.string.fastboot_row_body, toFastboot);
            row(R.string.remove_row, R.string.remove_row_body, () ->
                    confirm(R.string.remove_title, getString(R.string.remove_confirm), R.string.remove, true, () -> maintenance(false)));
        } else if (installed) {
            title.setText(packageTitle());
            boolean fits = selected.size <= installedSystem;
            show(body, getString(fits ? R.string.update_body : R.string.update_too_big));
            if (fits) primary(R.string.update, () -> confirm(R.string.update_title, getString(R.string.update_confirm), R.string.update, false, this::update));
            else if (spaceReady && maxGb >= MIN_GB) primary(R.string.replace, this::askInstall);
            secondary(R.string.back, () -> { selected = null; clearNotice(); render(); });
            if (fits && spaceReady && maxGb >= MIN_GB) row(R.string.replace_row, R.string.replace_row_body, this::askInstall);
        } else if (selected == null) {
            page(R.string.pick_title, R.string.pick_body);
            primary(R.string.pick, this::pickPackage);
        } else {
            title.setText(packageTitle());
            show(body, !spaceReady ? getString(R.string.measuring) : maxGb < MIN_GB
                    ? getString(R.string.no_space, gb(selected.size + MIN_GB * GIB - Math.max(0, free - reserve))) : getString(R.string.size_body));
            if (choosing) primary(R.string.install, this::askInstall);
            secondary(R.string.pick_other, this::pickPackage);
        }
        ((LinearLayout.LayoutParams) secondary.getLayoutParams()).topMargin = dp(primary.getVisibility() == View.VISIBLE ? 8 : 24);
        if (!working && job != Job.CHECK) row(R.string.log_row, 0, this::showLog);

        amount.setText(getString(R.string.amount, chosenGb));
        enabled(less, chosenGb > MIN_GB);
        enabled(more, chosenGb < maxGb);
        boolean planned = choosing || job == Job.INSTALL;
        long system = planned ? selected.size : installed ? installedSystem : 0;
        long data = planned ? chosenGb * GIB : installed ? installedData : 0;
        tablet.storage(total, system, data, MIN_GB, maxGb, choosing);
        tablet.labels(getString(R.string.android), total <= 0 ? "" : getString(R.string.size_free, gb(Math.max(0, free + (planned ? existing - system - data : 0)))),
                getString(R.string.ipados), getString(R.string.size, gb(system + data)));
        tablet.filled(job == Job.INSTALL ? phase == 2 || phase == 3 ? permille < 0 ? phase == 3 ? 1 : 0 : permille / 1000f : 0 : 1);
    }

    private long reserve = InstallPolicy.ANDROID_MARGIN;

    private String packageTitle() {
        return selected.version.isEmpty() ? selected.name : selected.name + " " + selected.version;
    }
    private String gb(long bytes) {
        double value = bytes / (double) GIB;
        return String.format(Locale.getDefault(), value < 10 ? "%.1f" : "%.0f", value);
    }
    private void page(int heading, int text) {
        title.setText(heading);
        show(body, text == 0 ? "" : getString(text));
    }
    private void primary(int label, Runnable run) { set(primary, label, run); }
    private void secondary(int label, Runnable run) { set(secondary, label, run); }
    private void set(TextView view, int label, Runnable run) {
        view.setVisibility(View.VISIBLE);
        view.setText(label);
        enabled(view, true);
        view.setOnClickListener(v -> run.run());
    }
    private void cancelButton() {
        if (!shell.cancellable()) return;
        secondary(R.string.cancel, () -> {
            if (shell.cancel()) {
                phaseName = getString(R.string.cancelling);
                enabled(secondary, false);
                show(body, phaseName);
            }
        });
    }
    private void notice(Tone kind, int text, String more) {
        tone = kind;
        notice = getString(text);
        noticeDetail = more == null ? "" : more;
    }
    private void clearNotice() { notice = noticeDetail = ""; }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private Typeface medium() { return Typeface.create("sans-serif-medium", Typeface.NORMAL); }
    private LinearLayout column() {
        LinearLayout view = new LinearLayout(this);
        view.setOrientation(LinearLayout.VERTICAL);
        return view;
    }
    private LinearLayout.LayoutParams full(int top) {
        LinearLayout.LayoutParams result = new LinearLayout.LayoutParams(-1, -2);
        result.topMargin = dp(top);
        return result;
    }
    private TextView text(LinearLayout parent, int size, int color, int top) {
        TextView view = new TextView(this);
        view.setTextSize(size);
        view.setTextColor(color);
        parent.addView(view, full(top));
        return view;
    }
    private void show(TextView view, CharSequence text) {
        view.setText(text);
        view.setVisibility(text == null || text.length() == 0 ? View.GONE : View.VISIBLE);
    }
    private void enabled(View view, boolean on) {
        view.setEnabled(on);
        view.setAlpha(on ? 1 : .4f);
    }
    private GradientDrawable shape(int color, int radius) {
        GradientDrawable shape = new GradientDrawable();
        shape.setColor(color);
        shape.setCornerRadius(dp(radius));
        return shape;
    }
    private RippleDrawable pressable(int color, int over, int radius) {
        return new RippleDrawable(ColorStateList.valueOf((over & 0xFFFFFF) | 0x24000000),
                color == 0 ? null : shape(color, radius), shape(Color.WHITE, radius));
    }
    private TextView button(boolean main) {
        TextView view = new TextView(this);
        view.setTextSize(16);
        view.setTypeface(medium());
        view.setGravity(Gravity.CENTER);
        view.setMinHeight(dp(52));
        view.setPadding(dp(20), dp(12), dp(20), dp(12));
        view.setTextColor(main ? actionInk : ink);
        view.setBackground(pressable(main ? action : raised, main ? actionInk : ink, 12));
        asButton(view);
        return view;
    }
    private TextView step(String sign, int description, int by) {
        TextView view = new TextView(this);
        view.setText(sign);
        view.setTextSize(24);
        view.setTextColor(ink);
        view.setGravity(Gravity.CENTER);
        view.setBackground(pressable(raised, ink, 12));
        view.setContentDescription(getString(description));
        asButton(view);
        view.setOnClickListener(v -> {
            preferredGb = chosenGb = Math.max(MIN_GB, Math.min(maxGb, chosenGb + by));
            render();
        });
        sizer.addView(view, new LinearLayout.LayoutParams(dp(52), dp(52)));
        return view;
    }
    private void asButton(View view) {
        view.setFocusable(true);
        view.setClickable(true);
        view.setAccessibilityDelegate(new View.AccessibilityDelegate() {
            @Override public void onInitializeAccessibilityNodeInfo(View host, android.view.accessibility.AccessibilityNodeInfo info) {
                super.onInitializeAccessibilityNodeInfo(host, info);
                info.setClassName(android.widget.Button.class.getName());
            }
        });
    }
    private void row(int name, int about, Runnable run) {
        View hairline = new View(this);
        hairline.setBackgroundColor(line);
        rows.addView(hairline, new LinearLayout.LayoutParams(-1, Math.max(1, dp(1))));
        LinearLayout row = column();
        row.setGravity(Gravity.CENTER_VERTICAL);
        row.setMinimumHeight(dp(56));
        row.setPadding(0, dp(12), 0, dp(12));
        row.setBackground(pressable(0, ink, 4));
        TextView label = text(row, 16, about == 0 ? second : ink, 0);
        label.setText(name);
        if (about != 0) text(row, 14, second, 4).setText(about);
        asButton(row);
        row.setOnClickListener(v -> run.run());
        rows.addView(row, full(0));
    }
    private void confirm(int heading, String text, int yes, boolean danger, Runnable run) {
        dialog(new AlertDialog.Builder(this).setCustomTitle(heading(heading)).setMessage(text)
                .setNegativeButton(R.string.cancel, null).setPositiveButton(yes, (d, w) -> run.run()), danger ? red : ink);
    }
    private TextView heading(int text) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(20);
        view.setTypeface(medium());
        view.setTextColor(ink);
        view.setPadding(dp(24), dp(24), dp(24), dp(4));
        view.setAccessibilityHeading(true);
        return view;
    }
    private AlertDialog dialog(AlertDialog.Builder builder, int color) {
        AlertDialog dialog = builder.create();
        dialog.show();
        if (dialog.getWindow() != null)
            dialog.getWindow().setBackgroundDrawable(new InsetDrawable(shape(dark ? 0xFF232325 : 0xFFFFFFFF, 20), dp(16)));
        TextView words = dialog.findViewById(android.R.id.message);
        if (words != null) {
            words.setTextColor(second);
            words.setTextSize(16);
        }
        for (int which : new int[]{AlertDialog.BUTTON_POSITIVE, AlertDialog.BUTTON_NEGATIVE})
            if (dialog.getButton(which) != null) {
                dialog.getButton(which).setAllCaps(false);
                dialog.getButton(which).setTextColor(which == AlertDialog.BUTTON_POSITIVE ? color : second);
            }
        return dialog;
    }
    private void showLog() {
        String all;
        synchronized (journal) { all = journal.toString(); }
        TextView view = new TextView(this);
        view.setText(all);
        view.setTextSize(12);
        view.setTypeface(Typeface.MONOSPACE);
        view.setTextColor(second);
        view.setTextIsSelectable(true);
        view.setPadding(dp(24), dp(12), dp(24), dp(12));
        ScrollView scroll = new ScrollView(this);
        scroll.addView(view);
        dialog(new AlertDialog.Builder(this).setCustomTitle(heading(R.string.log_row)).setView(scroll)
                .setNegativeButton(R.string.close, null).setPositiveButton(R.string.copy, (d, w) -> {
                    ((ClipboardManager) getSystemService(CLIPBOARD_SERVICE)).setPrimaryClip(ClipData.newPlainText("HakiOS", all));
                    if (android.os.Build.VERSION.SDK_INT < 33) Toast.makeText(this, R.string.copied, Toast.LENGTH_SHORT).show();
                }), ink);
        scroll.post(() -> scroll.fullScroll(View.FOCUS_DOWN));
    }

    private void log(String line) {
        synchronized (journal) {
            journal.append(line).append('\n');
            if (journal.length() > 400_000) journal.delete(0, 100_000);
        }
    }
    private void begin(Job next, boolean cancellable) {
        job = next;
        shell.begin(cancellable);
        clearNotice();
        phase = 0;
        staged = false;
        permille = -1;
        phaseName = getString(R.string.phase_prepare);
        phaseDetail = "";
        if (next == Job.INSTALL || next == Job.UPDATE || next == Job.START)
            getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        render();
    }
    private void finish(Runnable result) {
        shell.end();
        runOnUiThread(() -> {
            job = Job.IDLE;
            getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
            if (result != null) result.run();
            render();
        });
    }
    private void phase(int number, String name) {
        phase = number;
        phaseStarted = SystemClock.elapsedRealtime();
        log("== " + name);
        runOnUiThread(() -> {
            phaseName = name;
            phaseDetail = "";
            permille = -1;
            render();
        });
    }
    private void transferred(long bytes, long size, long started) {
        long elapsed = Math.max(1, SystemClock.elapsedRealtime() - started);
        double rate = bytes * 1000.0 / elapsed;
        long left = rate > 0 ? (long) ((size - bytes) / rate) : 0;
        runOnUiThread(() -> {
            if (shell.cancelled()) return;
            permille = (int) (1000.0 * bytes / size);
            phaseDetail = getString(R.string.transfer, gb(bytes), gb(size), (int) (rate / 1_000_000),
                    String.format(Locale.ROOT, "%d:%02d", left / 60, left % 60));
            render();
        });
    }
    private void outputLine(String raw) {
        String line = InstallPolicy.cleanOutput(raw);
        log(line);
        if (shell.cancelled() || phase == 0) return;
        int allocation = InstallPolicy.allocationPercent(line);
        if (allocation >= 0 && phase == 1) runOnUiThread(() -> { permille = allocation * 10; render(); });
        if (staged && allocation == 100 && phase == 1) phase(2, getString(R.string.phase_write));
        int writing = InstallPolicy.systemPercent(line);
        if (staged && writing >= 0 && (phase == 1 || phase == 2)) {
            if (phase != 2) phase(2, getString(R.string.phase_write));
            HakiosPackage info = selected;
            if (info != null) transferred(info.size / 100 * writing, info.size, phaseStarted);
        }
    }

    private void checkTablet() {
        trusted = false;
        begin(Job.CHECK, false);
        worker.execute(() -> {
            String problem = null;
            try {
                String name = shell.user("getprop ro.product.device", 10000).require().trim();
                if (!"nabu".equals(name)) throw new IOException(getString(R.string.wrong_device, name));
                boolean allowed;
                try {
                    Shell.Result id = shell.run("id", 60000);
                    allowed = id.code == 0 && id.output.matches("(?s).*\\buid=0(?:\\D.*|$)");
                } catch (IOException e) { allowed = false; }
                if (!allowed) throw new IOException(getString(R.string.no_root));
                measure(null);
            } catch (Exception e) {
                problem = String.valueOf(e.getMessage());
                log("Check: " + problem);
            }
            String found = problem;
            finish(() -> {
                trusted = found == null;
                deviceProblem = found == null ? "" : found;
                Uri next = pendingPackage;
                pendingPackage = null;
                if (trusted && next != null) runOnUiThread(() -> readPackage(next));
            });
        });
    }

    private void measure(HakiosPackage info) throws IOException, InterruptedException {
        boolean present = InstallPolicy.isInstalled(shell.always("gsi_tool status", 15000).require());
        long system = 0, data = 0;
        if (present) {
            try {
                DsuUpdate.Metadata meta = DsuUpdate.parseLpMetadata(lpMetadata());
                system = meta.systemSize;
                data = meta.userdataSize;
            } catch (IOException | RuntimeException e) { log("Installed sizes: " + e.getMessage()); }
        }
        Shell.Result usage = shell.always("du -sk /data/gsi/dsu 2>/dev/null", 15000);
        long old = usage.code == 0 && !usage.output.trim().isEmpty() ? Long.parseLong(usage.output.trim().split("\\s+")[0]) * 1024 : 0;
        StatFs disk = new StatFs("/data");
        long all = disk.getTotalBytes(), available = disk.getAvailableBytes(), kept = androidReserve();
        long most = info == null ? 0 : InstallPolicy.maxUserdata(available, old, info.size, kept, false);
        long finalSystem = system, finalData = data;
        runOnUiThread(() -> {
            installed = present;
            installedSystem = finalSystem;
            installedData = finalData;
            existing = old;
            total = all;
            free = available;
            reserve = kept;
            maxGb = most;
            spaceReady = info != null;
            chosenGb = InstallPolicy.chosenUserdata(preferredGb, most);
            render();
        });
    }
    private long androidReserve() throws IOException, InterruptedException {
        String bytes = shell.always("case $(getprop ro.virtual_ab.enabled) in 1|true) name=$(getprop ro.boot.super_partition); "
                + "blockdev --getsize64 /dev/block/by-name/\"${name:-super}\" ;; *) echo 0 ;; esac", 15000).require().trim();
        try { return Math.max(InstallPolicy.ANDROID_MARGIN, Long.parseLong(bytes)); }
        catch (NumberFormatException e) { throw new IOException("Could not read Android's storage reserve", e); }
    }
    private byte[] lpMetadata() throws IOException, InterruptedException {
        String active = shell.always("cat /metadata/gsi/dsu/active 2>/dev/null || true", 15000).require();
        String listing = shell.always("ls -1 /metadata/gsi/dsu/*/lp_metadata 2>/dev/null || true", 15000).require();
        return shell.read("cat \"" + DsuUpdate.lpMetadataPath(DsuUpdate.resolveActiveSlot(active, listing)) + "\"", 1 << 20);
    }

    private void pickPackage() { pick(PICK_PACKAGE); }
    private void pick(int request) {
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
        intent.addCategory(Intent.CATEGORY_OPENABLE);
        intent.setType("*/*");
        startActivityForResult(intent, request);
    }
    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (request == PICK_PACKAGE) {
            if (!trusted) pendingPackage = uri;
            else if (job == Job.IDLE) readPackage(uri);
        } else if (request == PICK_BOOT && trusted && job == Job.IDLE) keepBoot(uri);
    }
    private String fileName(Uri uri) {
        try (Cursor cursor = getContentResolver().query(uri, new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
            if (cursor != null && cursor.moveToFirst() && cursor.getString(0) != null) return cursor.getString(0);
        }
        return "";
    }
    private void readPackage(Uri uri) {
        begin(Job.READ, true);
        worker.execute(() -> {
            HakiosPackage info = null;
            Exception failure = null;
            try {
                info = HakiosPackage.read(this, shell, uri, fileName(uri));
                shell.commit();
                runOnUiThread(() -> spaceReady = false);
                measure(info);
            } catch (Exception e) {
                info = null;
                failure = e;
                log("Package: " + e.getMessage());
            }
            HakiosPackage read = info;
            Exception problem = failure;
            boolean stopped = shell.cancelled();
            finish(() -> {
                if (read != null) selected = read;
                else if (!stopped) notice(Tone.BAD, R.string.package_failed, String.valueOf(problem.getMessage()));
            });
        });
    }

    private void askInstall() {
        boolean replaces = installed || existing > 0;
        if (installed) {
            chosenGb = InstallPolicy.chosenUserdata(Math.max(MIN_GB, installedData / GIB), maxGb);
        }
        confirm(replaces ? R.string.replace_title : R.string.install_title, getString(replaces ? R.string.replace_confirm : R.string.install_confirm, chosenGb),
                replaces ? R.string.replace : R.string.install, replaces, this::install);
    }
    private void install() {
        if (job != Job.IDLE || selected == null || chosenGb < MIN_GB || chosenGb > maxGb) return;
        HakiosPackage info = selected;
        long wanted = chosenGb;
        begin(Job.INSTALL, true);
        worker.execute(() -> {
            boolean touched = false;
            Exception failure = null;
            long granted = wanted;
            try {
                try (InputStream source = info.open(this, shell)) {
                    if (source.read() == -1) throw new IOException(getString(R.string.damaged_package));
                }
                long kept = androidReserve();
                Process wipe = shell.start(WIPE, true, true);
                touched = true;
                shell.await(wipe, WIPE, 120000, true).require();
                granted = Math.min(granted, InstallPolicy.maxUserdata(new StatFs("/data").getAvailableBytes(), 0, info.size, kept, false));
                boolean file = false;
                while (true) {
                    shell.check();
                    if (granted < MIN_GB) throw new IOException(getString(R.string.allocation_failed));
                    long now = granted;
                    runOnUiThread(() -> chosenGb = now);
                    phase(1, getString(R.string.phase_reserve, granted));
                    staged = file;
                    String command = InstallPolicy.command(info.size, granted, file, TEMP);
                    Shell.Result result = file ? shell.run(command, 7200000)
                            : shell.pipe(() -> info.open(this, shell), info.size, command, getString(R.string.damaged_package),
                                    () -> phase(2, getString(R.string.phase_write)), this::transferred);
                    if (result.code == 0) break;
                    if (result.source) result.require();
                    if (InstallPolicy.spaceRefusal(result.all())) {
                        long next = InstallPolicy.smaller(granted);
                        if (next == 0) throw new IOException(getString(R.string.allocation_failed));
                        shell.run(WIPE, 120000).require();
                        granted = next;
                        continue;
                    }
                    if (file) result.require();
                    shell.run(WIPE, 120000).require();
                    shell.run("rm -f " + TEMP, 15000).require();
                    granted = Math.min(granted, InstallPolicy.maxUserdata(new StatFs("/data").getAvailableBytes(), 0, info.size, kept, true));
                    if (granted < MIN_GB) result.require();
                    phase(4, getString(R.string.phase_copy));
                    shell.pipe(() -> info.open(this, shell), info.size, "umask 077; cat > " + TEMP, getString(R.string.damaged_package),
                            () -> { }, this::transferred).require();
                    file = true;
                }
                staged = false;
                phase(3, getString(R.string.phase_check));
                shell.run("rm -f " + TEMP, 15000).require();
                shell.run("gsi_tool disable", 30000).require();
                if (!InstallPolicy.isInstalled(shell.run("gsi_tool status", 15000).require()))
                    throw new IOException(getString(R.string.not_confirmed));
                shell.commit();
                storeBoot(info.boot);
                state().edit().putString("fresh", BootImage.identity(lpMetadata())).commit();
            } catch (Exception e) { failure = e; }
            boolean stopped = shell.cancelled();
            boolean left = false;
            if (failure != null) {
                log((stopped ? "Cancelled: " : "Failed: ") + failure.getMessage());
                if (touched) {
                    phase(0, getString(R.string.phase_clean));
                    try {
                        shell.always(WIPE + "; rm -f " + TEMP, 120000);
                        left = InstallPolicy.isInstalled(shell.always("gsi_tool status", 15000).require());
                    } catch (Exception e) { left = true; }
                }
            }
            try { measure(failure == null ? null : info); }
            catch (Exception e) { log("Storage: " + e.getMessage()); }
            Exception problem = failure;
            boolean dirty = left, asked = wanted != granted;
            finish(() -> {
                broken = dirty;
                if (problem == null) {
                    selected = null;
                    if (asked) notice(Tone.PLAIN, R.string.less_granted, "");
                } else if (stopped) notice(Tone.PLAIN, R.string.cancelled, "");
                else notice(Tone.BAD, R.string.install_failed, InstallPolicy.failureSummary(String.valueOf(problem.getMessage())));
            });
        });
    }

    private void update() {
        if (job != Job.IDLE || selected == null || !installed) return;
        HakiosPackage info = selected;
        begin(Job.UPDATE, true);
        worker.execute(() -> {
            Exception failure = null;
            boolean writing = false;
            try {
                DsuUpdate.Metadata meta = DsuUpdate.parseLpMetadata(lpMetadata());
                DsuUpdate.verifyDeviceSize(Long.parseLong(shell.run("blockdev --getsize64 " + DsuUpdate.USERDATA_DEVICE, 15000).require().trim()), meta.devSize);
                DsuUpdate.Plan plan = DsuUpdate.buildPlan(meta, info.size);
                if (new StatFs("/data").getAvailableBytes() < info.size + (64L << 20)) throw new IOException(getString(R.string.no_copy_space, gb(info.size)));
                phase(4, getString(R.string.phase_copy));
                shell.run("rm -f " + TEMP, 15000).require();
                shell.pipe(() -> info.open(this, shell), info.size, "umask 077; cat > " + TEMP, getString(R.string.damaged_package),
                        () -> { }, this::transferred).require();
                if (Long.parseLong(shell.run("stat -c %s " + TEMP, 15000).require().trim()) != info.size)
                    throw new IOException(getString(R.string.damaged_package));
                shell.commit();
                writing = true;
                phase(2, getString(R.string.phase_write));
                long written = 0, started = SystemClock.elapsedRealtime();
                for (DsuUpdate.WriteOp op : plan.writes) {
                    for (long done = 0; done < op.countBlocks; ) {
                        long part = Math.min(op.countBlocks - done, (256L << 20) / DsuUpdate.BLOCK_SIZE);
                        shell.always(DsuUpdate.writeExtentCommand(TEMP, new DsuUpdate.WriteOp(op.skipBlocks + done, op.seekBlocks + done, part)), 600000).require();
                        done += part;
                        written += part * DsuUpdate.BLOCK_SIZE;
                        transferred(written, info.size, started);
                    }
                }
                phase(3, getString(R.string.phase_check));
                storeBoot(info.boot);
            } catch (Exception e) {
                failure = e;
                log("Update: " + e.getMessage());
            }
            try {
                shell.always("rm -f " + TEMP, 15000);
                measure(failure == null ? null : info);
            } catch (Exception e) { log("Storage: " + e.getMessage()); }
            Exception problem = failure;
            boolean stopped = shell.cancelled(), half = writing;
            finish(() -> {
                if (problem == null) {
                    selected = null;
                    notice(Tone.GOOD, R.string.updated, "");
                } else if (stopped) notice(Tone.PLAIN, R.string.cancelled, "");
                else notice(Tone.BAD, half ? R.string.update_half : R.string.update_failed, InstallPolicy.failureSummary(String.valueOf(problem.getMessage())));
            });
        });
    }

    private SharedPreferences state() { return getSharedPreferences("hakios", MODE_PRIVATE); }
    private File bootFile() { return new File(getFilesDir(), "boot.img"); }
    private void storeBoot(byte[] image) throws IOException {
        if (image == null) {
            Files.deleteIfExists(bootFile().toPath());
            return;
        }
        File fresh = new File(getFilesDir(), "boot.new");
        Files.write(fresh.toPath(), image);
        Files.move(fresh.toPath(), bootFile().toPath(), StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.ATOMIC_MOVE);
    }
    private void keepBoot(Uri uri) {
        begin(Job.READ, true);
        worker.execute(() -> {
            Exception failure = null;
            try (InputStream in = shell.track(getContentResolver().openInputStream(uri))) {
                byte[] image = BootImage.readAll(in);
                BootImage.readArguments(image);
                storeBoot(image);
            } catch (Exception e) {
                failure = e;
                log("Boot image: " + e.getMessage());
            }
            Exception problem = failure;
            finish(() -> {
                if (problem != null) notice(Tone.BAD, R.string.boot_wrong, String.valueOf(problem.getMessage()));
                else askStart();
            });
        });
    }
    private void askStart() {
        if (!bootFile().isFile()) {
            confirm(R.string.boot_pick_title, getString(R.string.boot_pick_body), R.string.pick_file, false, () -> pick(PICK_BOOT));
            return;
        }
        String text = getString(R.string.start_confirm);
        if (!state().getBoolean("slot", false)) text += "\n\n" + getString(R.string.start_first);
        confirm(R.string.start_title, text, R.string.start, false, this::startIpados);
    }
    private void startIpados() {
        if (job != Job.IDLE || !installed || !InstallPolicy.SLOT_START) return;
        begin(Job.START, false);
        worker.execute(() -> {
            Exception failure = null;
            File ready = new File(getFilesDir(), "start.img");
            try {
                String identity = BootImage.identity(lpMetadata());
                boolean first = identity.equals(state().getString("fresh", ""));
                byte[] image = BootImage.forInstallation(Files.readAllBytes(bootFile().toPath()), identity, first, System.currentTimeMillis() / 1000);
                Files.write(ready.toPath(), image);
                armSlot(ready, image);
                SharedPreferences.Editor edit = state().edit().putBoolean("slot", true);
                if (first) edit.remove("fresh");
                edit.commit();
                shell.always("sync; svc power reboot || reboot", 30000).require();
                Thread.sleep(60000);
                throw new IOException(getString(R.string.restart_yourself));
            } catch (Exception e) {
                failure = e;
                log("Start: " + e.getMessage());
            } finally { ready.delete(); }
            Exception problem = failure;
            finish(() -> notice(Tone.BAD, R.string.start_failed, String.valueOf(problem.getMessage())));
        });
    }
    private static final String SLOTS = "by=''; for dir in /dev/block/by-name /dev/block/bootdevice/by-name /dev/block/platform/soc/1d84000.ufshc/by-name; do "
            + "if [ -b \"$dir/boot_a\" ] && [ -b \"$dir/boot_b\" ]; then by=\"$dir\"; break; fi; done; "
            + "[ -n \"$by\" ] || { echo 'boot_a and boot_b were not found' >&2; exit 1; }; "
            + "active=$(readlink -f \"$by/boot%1$s\"); target=$(readlink -f \"$by/boot%2$s\"); xbl=$(readlink -f \"$by/xbl%2$s\"); "
            + "[ -b \"$active\" ] && [ -b \"$target\" ] && [ -b \"$xbl\" ] || { echo 'a boot partition is missing' >&2; exit 1; }; "
            + "printf '%%s\\n%%s\\n%%s\\n%%s\\n%%s\\n' \"$active\" \"$target\" \"$(blockdev --getsize64 \"$target\")\" \"$xbl\" \"$by\"";

    /** Writes the image to the slot Android does not use and makes that slot the next one to start, once. */
    private void armSlot(File file, byte[] image) throws IOException, InterruptedException {
        String active = shell.always("getprop ro.boot.slot_suffix", 10000).require().trim();
        String target = AbSlotBoot.inactiveSuffix(active);
        String[] found = shell.always(String.format(Locale.ROOT, SLOTS, active, target), 15000).require().trim().split("\\r?\\n");
        if (found.length < 5) throw new IOException("could not find the boot partitions");
        String activeDev = found[0].trim(), targetDev = found[1].trim(), xbl = found[3].trim(), by = found[4].trim();
        if (image.length > Long.parseLong(found[2].trim())) throw new IOException(getString(R.string.boot_wrong));
        String helper = new File(getApplicationInfo().nativeLibraryDir, "libhakios_bootlun.so").getAbsolutePath();
        shell.always("[ -x \"" + helper + "\" ]", 10000).require();
        String disk = AbSlotBoot.resolveLun(activeDev);
        if (activeDev.equals(targetDev) || !disk.equals(AbSlotBoot.resolveLun(targetDev)))
            throw new IOException("unexpected boot partitions " + activeDev + ", " + targetDev);
        long size = Long.parseLong(shell.always("blockdev --getsize64 \"" + disk + "\"", 15000).require().trim());

        byte[] head = shell.read(AbSlotBoot.readBlockCommand(disk, 4096, 1, 1), 4096);
        byte[] small = AbSlotBoot.rd64(head, 0) == AbSlotBoot.GPT_SIGNATURE ? null : shell.read(AbSlotBoot.readBlockCommand(disk, 512, 1, 1), 512);
        int block = AbSlotBoot.detectBlockSize(small, head);
        byte[] header = block == 4096 ? head : small;
        long last = size / block - 1, spareAt = AbSlotBoot.rd64(header, 32), entriesAt = AbSlotBoot.rd64(header, 72);
        int count = AbSlotBoot.rd32(header, 80), each = AbSlotBoot.rd32(header, 84);
        if (count <= 0 || count > 1024 || each < 128 || each > 4096 || spareAt <= 1 || spareAt > last)
            throw new IOException("unexpected partition table");
        byte[] spare = shell.read(AbSlotBoot.readBlockCommand(disk, block, spareAt, 1), block);
        long spareEntriesAt = AbSlotBoot.rd64(spare, 72);
        int blocks = (count * each + block - 1) / block;
        if (entriesAt < 2 || entriesAt + blocks - 1 > last || spareEntriesAt < 2 || spareEntriesAt + blocks - 1 > last)
            throw new IOException("unexpected partition table");
        byte[] entries = shell.read(AbSlotBoot.readBlockCommand(disk, block, entriesAt, blocks), blocks * block);
        byte[] spareEntries = shell.read(AbSlotBoot.readBlockCommand(disk, block, spareEntriesAt, blocks), blocks * block);
        byte[][] before = {header.clone(), entries.clone(), spare.clone(), spareEntries.clone()};
        AbSlotBoot.prepareOneShotGpt(header, entries, spare, spareEntries, block, last, active);
        if (shell.always(AbSlotBoot.readBootLunCommand(helper, xbl), 15000).code != 10 + AbSlotBoot.bootLunForSuffix(active))
            throw new IOException(getString(R.string.slot_lun));
        String differs = shell.always(AbSlotBoot.compareFirmwareCommand(by, AbSlotBoot.firmware(entries, count, each)), 120000).require().trim();
        if (!differs.isEmpty()) throw new IOException(getString(R.string.slot_firmware, differs.replaceAll("\\s+", ", ")));
        byte[] vbmeta = shell.read("head -c 4 \"" + by + "/vbmeta" + target + "\"", 4), dtbo = shell.read("head -c 4 \"" + by + "/dtbo" + target + "\"", 4);
        if (!Arrays.equals(vbmeta, new byte[]{'A', 'V', 'B', '0'}) || !Arrays.equals(dtbo, new byte[]{(byte) 0xd7, (byte) 0xb7, (byte) 0xab, 0x1e}))
            throw new IOException(getString(R.string.slot_firmware, "vbmeta, dtbo"));

        shell.always(AbSlotBoot.flashCommand(file.getAbsolutePath(), targetDev, activeDev), 120000).require();
        StringBuilder wanted = new StringBuilder();
        for (byte b : DsuUpdate.sha256(image, 0, image.length)) wanted.append(String.format(Locale.ROOT, "%02x", b & 0xff));
        String written = shell.always("echo 3 > /proc/sys/vm/drop_caches; head -c " + image.length + " \"" + targetDev + "\" | sha256sum", 60000).require().trim();
        if (!written.startsWith(wanted.toString())) throw new IOException(getString(R.string.slot_damaged));

        long[] at = {1, entriesAt, spareAt, spareEntriesAt};
        try {
            byte[][] after = {header, entries, spare, spareEntries};
            table(disk, block, at, after);
            shell.always("sync; echo 3 > /proc/sys/vm/drop_caches", 30000).require();
            for (int i = 0; i < at.length; i++) {
                if (!Arrays.equals(after[i], shell.read(AbSlotBoot.readBlockCommand(disk, block, at[i], after[i].length / block), after[i].length)))
                    throw new IOException(getString(R.string.slot_damaged));
            }
            shell.always(AbSlotBoot.setBootLunCommand(helper, xbl, AbSlotBoot.bootLunForSuffix(target)), 15000).require();
        } catch (IOException | InterruptedException | RuntimeException e) {
            table(disk, block, at, before);
            shell.always(AbSlotBoot.setBootLunCommand(helper, xbl, AbSlotBoot.bootLunForSuffix(active)), 15000);
            shell.always("sync", 30000);
            throw e;
        }
        log("boot" + target + " starts once, Android stays in boot" + active);
    }
    private void table(String disk, int block, long[] at, byte[][] parts) throws IOException, InterruptedException {
        for (int i = parts.length - 1; i >= 0; i--) {
            shell.write("umask 077; cat > " + TEMP_GPT, parts[i]);
            shell.always(AbSlotBoot.writeBlockCommand(TEMP_GPT, disk, block, at[i], parts[i].length / block) + "; rc=$?; rm -f " + TEMP_GPT + "; exit $rc", 30000).require();
        }
    }

    private void maintenance(boolean fastboot) {
        if (job != Job.IDLE || !trusted) return;
        begin(fastboot ? Job.FASTBOOT : Job.REMOVE, false);
        worker.execute(() -> {
            Exception failure = null;
            try {
                if (fastboot) shell.always("reboot bootloader", 60000).require();
                else {
                    shell.always(WIPE + "; rm -f " + TEMP, 120000);
                    if (InstallPolicy.isInstalled(shell.always("gsi_tool status", 15000).require())) throw new IOException(getString(R.string.not_removed));
                    storeBoot(null);
                    state().edit().remove("fresh").commit();
                    measure(null);
                }
            } catch (Exception e) {
                failure = e;
                log("Maintenance: " + e.getMessage());
            }
            Exception problem = failure;
            finish(() -> {
                if (!fastboot) {
                    broken = problem != null;
                    selected = null;
                    if (problem == null) notice(Tone.GOOD, R.string.removed, "");
                }
                if (problem != null) notice(Tone.BAD, fastboot ? R.string.fastboot_failed : R.string.remove_failed, String.valueOf(problem.getMessage()));
            });
        });
    }

    @Override public void onBackPressed() {
        if (job != Job.IDLE && job != Job.CHECK) Toast.makeText(this, R.string.busy, Toast.LENGTH_SHORT).show();
        else if (selected != null) { selected = null; clearNotice(); render(); }
        else super.onBackPressed();
    }
    @Override public void onDestroy() {
        destroyed = true;
        shell.cancel();
        worker.shutdown();
        super.onDestroy();
    }
}
