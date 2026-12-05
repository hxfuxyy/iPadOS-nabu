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
import android.widget.Button;
import android.widget.ImageView;
import android.widget.FrameLayout;
import android.widget.SeekBar;
import android.graphics.Typeface;
import android.graphics.LinearGradient;
import android.graphics.Shader;
import android.graphics.drawable.InsetDrawable;
import android.graphics.drawable.RippleDrawable;
import android.graphics.drawable.StateListDrawable;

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
    private static final int PICK_BOOT = 2;
    private static final String TEMP = "/data/local/tmp/hakios.img";
    private static final String TEMP_BOOT = "/data/local/tmp/hakios-boot.img";
    private static final String TEMP_GPT = "/data/local/tmp/hakios-gpt.bin";
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final Object processLock = new Object();
    private volatile boolean cancelled, destroyed;
    private volatile Process activeProcess;
    private InputStream activeInput;
    private boolean trusted, busy, installed, allowCancel;
    private boolean cancellationOpen;
    private TextView details, progressText, logView, storageValue, statusChip, retryNotice;
    private final StringBuilder sessionLog = new StringBuilder();
    private boolean logUpdatePending, spaceReady;
    private volatile int currentPhase;
    private volatile long phaseStarted;
    private volatile boolean stagedInstall;
    private Button retry, pick, install, updateSystem, cancel, cancelValidation, reboot, remove, logToggle;
    private PhaseBar progress;
    private long chosenGb;
    private SeekBar dataBar;
    private TextView spaceInfo, percent;
    private volatile long existingDsu = 0, maxGb = 0;
    private static final long GIB = InstallPolicy.GIB;
    private static final int MIN_GB = InstallPolicy.MIN_GB;
    private PackageInfo selected;

    private static final int INK = 0xFF0B2433, TEXT = 0xFFF4FAFF, DIM = 0xFFD2E1EF, TRACK = 0x67203149,
            ACCENT = 0xFFABDDEB, MINT = 0xFFADEAD4, GOLD = 0xFFFFD38E, RED = 0xFFFFBBC6;
    private static final String BOOT_COMMAND = "fastboot boot hakios.img";
    private static final String BOOT_REPORT = String.join("\n",
            "for prop in ro.boot.slot_suffix ro.boot.verifiedbootstate ro.boot.flash.locked ro.build.version.incremental; do",
            "    value=$(getprop \"$prop\")",
            "    printf '%s=%s\\n' \"$prop\" \"${value:-unknown}\"",
            "done",
            "uname -r",
            "config=$(zcat /proc/config.gz 2>/dev/null | grep -E '^(CONFIG_KEXEC=|# CONFIG_KEXEC is not set$)')",
            "printf '%s\\n' \"${config:-CONFIG_KEXEC=unknown}\"",
            "for dir in /dev/block/by-name /dev/block/bootdevice/by-name /dev/block/platform/soc/1d84000.ufshc/by-name; do",
            "    [ -b \"$dir/boot_a\" ] || [ -b \"$dir/boot_b\" ] || continue",
            "    printf '%s\\n' \"$dir\"",
            "    for name in abl_a abl_b boot_a boot_b vendor_boot_a vendor_boot_b dtbo_a dtbo_b vbmeta_a vbmeta_b recovery recovery_a recovery_b misc super esp; do",
            "        if [ -b \"$dir/$name\" ]; then state=present; else state=not-visible; fi",
            "        printf '%s=%s\\n' \"$name\" \"$state\"",
            "    done",
            "    exit 0",
            "done",
            "printf '%s\\n' 'by-name=unknown'");

    private enum Job { IDLE, CHECK, VALIDATE, INSTALL, UPDATE_CHECK, UPDATE, REMOVE, REBOOT, BOOT_REPORT, AB_BOOT }
    private Job job = Job.IDLE;
    private boolean cleanupRequired, wide, refreshingStorage;
    private long preferredGb = InstallPolicy.DEFAULT_USERDATA_GIB;
    private Uri pendingImage;
    private long androidFree, reserveBytes;
    private TextView imageNote, imageMeta, compatibilityNote, storageRange, storageBreakdown, installHint;
    private TextView installNotice, phaseLabel, installError, bootHeading;
    private Button copyCommand, installDetails, refreshStorage, bootReport, bootNoPc;
    private LinearLayout imageCard, storageCard, installCard, bootCard, visualGrid, logPanel;
    private LinearLayout leftColumn, rightColumn, bootContent, workContent;
    private StorageBar storageChart;

    @Override public void onCreate(Bundle saved) {
        super.onCreate(saved);
        if (saved != null) preferredGb = saved.getLong("preferredDataGiB", InstallPolicy.DEFAULT_USERDATA_GIB);
        getWindow().setDecorFitsSystemWindows(false);
        getWindow().setStatusBarColor(android.graphics.Color.TRANSPARENT);
        getWindow().setNavigationBarColor(android.graphics.Color.TRANSPARENT);
        getWindow().setNavigationBarContrastEnforced(false);
        FrameLayout backdrop = new FrameLayout(this);
        backdrop.setBackground(new GlassDrawable.Backdrop());
        ScrollView scroll = new ScrollView(this);
        scroll.setFillViewport(true);
        scroll.setClipToPadding(true);
        backdrop.addView(scroll, new FrameLayout.LayoutParams(-1, -1));
        FrameLayout frame = new FrameLayout(this);
        LinearLayout body = column();
        FrameLayout.LayoutParams centered = new FrameLayout.LayoutParams(
                -1, -2, android.view.Gravity.TOP | android.view.Gravity.CENTER_HORIZONTAL);
        frame.addView(body, centered);
        scroll.setOnApplyWindowInsetsListener((v, insets) -> {
            android.graphics.Insets bars = insets.getInsets(
                    android.view.WindowInsets.Type.systemBars() | android.view.WindowInsets.Type.displayCutout());
            v.setPadding(bars.left, bars.top, bars.right, bars.bottom);
            return insets;
        });

        buildHeader(body);
        visualGrid = column();
        body.addView(visualGrid, fullWidth(18));
        leftColumn = column();
        rightColumn = column();
        buildImageCard();
        buildStorageCard();
        buildInstallCard();
        buildBootCard();
        reflow(false);
        buildLogs(body);

        frame.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) -> {
            int available = r - l;
            if (available <= 0) return;
            int width = Math.min(available, dp(1160));
            boolean useColumns = available >= dp(800) && getResources().getConfiguration().fontScale <= 1.25f;
            if (centered.width != width) {
                centered.width = width;
                body.requestLayout();
            }
            int gutter = dp(useColumns ? 32 : 16);
            if (body.getPaddingLeft() != gutter) body.setPadding(gutter, dp(16), gutter, dp(30));
            if (wide != useColumns) reflow(useColumns);
        });
        scroll.addView(frame);
        setContentView(backdrop);
        checkRoot();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        state.putLong("preferredDataGiB", preferredGb);
        super.onSaveInstanceState(state);
    }

    private void buildHeader(LinearLayout body) {
        LinearLayout hero = column();
        hero.setPadding(dp(22), dp(21), dp(22), dp(18));
        hero.setBackground(glass(31, 0xC6264A5D, 0xDE15243B, 0x9DC7F3FC, 0x466FA5BF));
        body.addView(hero, fullWidth(0));

        LinearLayout identity = new LinearLayout(this);
        identity.setGravity(android.view.Gravity.CENTER_VERTICAL);
        hero.addView(identity, fullWidth(0));
        ImageView symbol = new ImageView(this);
        symbol.setImageResource(R.drawable.ic_installer);
        symbol.setScaleType(ImageView.ScaleType.FIT_CENTER);
        symbol.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        identity.addView(symbol, new LinearLayout.LayoutParams(dp(60), dp(60)));
        LinearLayout titles = column();
        LinearLayout.LayoutParams titleLayout = new LinearLayout.LayoutParams(0, -2, 1);
        titleLayout.setMarginStart(dp(14));
        identity.addView(titles, titleLayout);
        heading(titles, R.string.app_name, 28);
        label(titles, R.string.subtitle, 14, DIM, 3);

        statusChip = label(hero, R.string.checking, 13, ACCENT, 16);
        statusChip.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        statusChip.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        LinearLayout.LayoutParams chipLayout = new LinearLayout.LayoutParams(-2, -2);
        chipLayout.topMargin = dp(16);
        statusChip.setLayoutParams(chipLayout);
        statusChip.setPadding(dp(12), dp(6), dp(12), dp(6));
        setDeviceStatus(R.string.checking, ACCENT);
        compatibilityNote = label(hero, "", 14, DIM, 4);
        compatibilityNote.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        retry = button(hero, R.string.retry, false, this::checkRoot);
    }

    private void buildImageCard() {
        imageCard = card(R.drawable.ic_glass_image, R.string.card_image, R.string.image_description);
        LinearLayout file = column();
        file.setPadding(dp(14), dp(12), dp(14), dp(12));
        file.setBackground(insetGlass());
        imageCard.addView(file, fullWidth(16));
        details = label(file, R.string.no_image, 15, TEXT, 0);
        details.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        details.setBreakStrategy(android.text.Layout.BREAK_STRATEGY_SIMPLE);
        imageMeta = label(file, R.string.image_extensions, 13, DIM, 4);
        imageNote = label(imageCard, "", 14, DIM, 10);
        imageNote.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        pick = button(imageCard, R.string.pick, true, () -> {
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, PICK);
        });
        cancelValidation = button(imageCard, R.string.cancel, false, this::cancelCurrentTask);
        label(imageCard, R.string.formats, 13, DIM, 10);
    }

    private void buildStorageCard() {
        storageCard = card(R.drawable.ic_glass_storage, R.string.card_space, R.string.storage_description);
        storageValue = label(storageCard, R.string.value_unavailable, 34, TEXT, 12);
        storageValue.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        dataBar = new SeekBar(this);
        dataBar.setMax(0);
        dataBar.setContentDescription(getString(R.string.card_space));
        dataBar.setProgressTintList(ColorStateList.valueOf(ACCENT));
        dataBar.setProgressBackgroundTintList(ColorStateList.valueOf(TRACK));
        dataBar.setThumbTintList(ColorStateList.valueOf(TEXT));
        storageCard.addView(dataBar, new LinearLayout.LayoutParams(-1, dp(48)));
        storageRange = label(storageCard, R.string.space_unknown, 13, DIM, 0);
        storageChart = new StorageBar();
        LinearLayout.LayoutParams chartLayout = new LinearLayout.LayoutParams(-1, dp(8));
        chartLayout.topMargin = dp(16);
        storageCard.addView(storageChart, chartLayout);
        storageBreakdown = label(storageCard, "", 13, DIM, 9);
        spaceInfo = label(storageCard, "", 13, GOLD, 8);
        refreshStorage = button(storageCard, R.string.storage_refresh, false, this::refreshSpace);
        dataBar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            @Override public void onProgressChanged(SeekBar bar, int value, boolean user) {
                if (user) {
                    preferredGb = value + MIN_GB;
                    setChosen(preferredGb);
                    controls();
                }
            }
            @Override public void onStartTrackingTouch(SeekBar bar) { }
            @Override public void onStopTrackingTouch(SeekBar bar) { }
        });
    }

    private void buildInstallCard() {
        installCard = card(R.drawable.ic_glass_install, R.string.card_install, 0);
        installHint = label(installCard, "", 14, DIM, 5);
        workContent = column();
        workContent.setPadding(dp(14), dp(11), dp(14), dp(13));
        workContent.setBackground(insetGlass());
        installCard.addView(workContent, fullWidth(14));
        phaseLabel = label(workContent, "", 13, ACCENT, 0);
        phaseLabel.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        phaseLabel.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        percent = label(workContent, "", 32, TEXT, 5);
        percent.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        percent.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        progress = new PhaseBar();
        LinearLayout.LayoutParams bar = new LinearLayout.LayoutParams(-1, dp(8));
        bar.topMargin = dp(8);
        workContent.addView(progress, bar);
        progressText = label(workContent, "", 13, DIM, 7);
        retryNotice = label(workContent, "", 13, GOLD, 7);
        retryNotice.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        installNotice = label(installCard, "", 15, MINT, 8);
        installNotice.setAccessibilityLiveRegion(View.ACCESSIBILITY_LIVE_REGION_POLITE);
        installError = label(installCard, "", 14, RED, 6);
        installError.setTextIsSelectable(true);
        installDetails = button(installCard, R.string.show_details, false, () -> toggleLogs(true));
        updateSystem = button(installCard, R.string.update_system, true, this::prepareSystemUpdate);
        install = button(installCard, R.string.install, true, this::confirmInstallation);
        cancel = button(installCard, R.string.cancel, false, this::cancelCurrentTask);
    }

    private void buildBootCard() {
        bootCard = card(R.drawable.ic_glass_boot, R.string.card_after, 0);
        bootHeading = label(bootCard, R.string.boot_waiting, 14, DIM, 5);
        bootContent = column();
        bootCard.addView(bootContent, fullWidth(0));
        bootNoPc = button(bootContent, R.string.ab_boot, true, () -> {
            if (busy || !trusted || !installed || cleanupRequired) return;
            Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT);
            intent.addCategory(Intent.CATEGORY_OPENABLE);
            intent.setType("*/*");
            startActivityForResult(intent, PICK_BOOT);
        });
        label(bootContent, R.string.instructions, 14, DIM, 8);
        TextView command = label(bootContent, BOOT_COMMAND, 14, ACCENT, 10);
        command.setTypeface(Typeface.MONOSPACE);
        command.setTextIsSelectable(true);
        command.setPadding(dp(12), dp(11), dp(12), dp(11));
        command.setBackground(insetGlass());
        copyCommand = button(bootContent, R.string.copy_command, false, () ->
                copy(getString(R.string.copy_command), BOOT_COMMAND, R.string.command_copied));
        reboot = button(bootContent, R.string.reboot, false, () ->
                confirm(R.string.reboot, R.string.reboot_confirm, R.string.reboot, () -> maintenance(true)));
        bootReport = button(bootCard, R.string.boot_report, false, this::showBootReport);
        remove = button(bootCard, R.string.remove, false, () ->
                confirm(R.string.remove, R.string.remove_confirm, R.string.remove_action, () -> maintenance(false)));
        remove.setTextColor(buttonText(false, RED));
    }

    private void buildLogs(LinearLayout body) {
        LinearLayout logs = column();
        logs.setPadding(dp(12), dp(2), dp(12), dp(10));
        logs.setBackground(panelGlass());
        body.addView(logs, fullWidth(16));
        logToggle = button(logs, R.string.show_details, false, () -> toggleLogs(logPanel.getVisibility() != View.VISIBLE));
        logPanel = column();
        logs.addView(logPanel, fullWidth(0));
        logPanel.setVisibility(View.GONE);
        button(logPanel, R.string.copy_log, false, () -> {
            String text;
            synchronized (sessionLog) { text = sessionLog.toString(); }
            copy(getString(R.string.copy_log), text, R.string.log_copied);
        });
        ScrollView logScroll = new ScrollView(this);
        logScroll.setNestedScrollingEnabled(true);
        logScroll.setBackground(insetGlass());
        LinearLayout.LayoutParams logLayout = new LinearLayout.LayoutParams(-1, dp(220));
        logLayout.topMargin = dp(10);
        logPanel.addView(logScroll, logLayout);
        logView = new TextView(this);
        logView.setTextColor(DIM);
        logView.setTextSize(12);
        logView.setTypeface(Typeface.MONOSPACE);
        logView.setTextIsSelectable(true);
        logView.setPadding(dp(12), dp(10), dp(12), dp(10));
        logScroll.addView(logView);
    }

    private void reflow(boolean useColumns) {
        wide = useColumns;
        visualGrid.removeAllViews();
        leftColumn.removeAllViews();
        rightColumn.removeAllViews();
        visualGrid.setOrientation(wide ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        if (wide) {
            LinearLayout.LayoutParams first = new LinearLayout.LayoutParams(0, -2, 1);
            first.setMarginEnd(dp(16));
            visualGrid.addView(leftColumn, first);
            visualGrid.addView(rightColumn, new LinearLayout.LayoutParams(0, -2, 1));
            leftColumn.addView(imageCard, fullWidth(0));
            leftColumn.addView(storageCard, fullWidth(16));
            rightColumn.addView(installCard, fullWidth(0));
            rightColumn.addView(bootCard, fullWidth(16));
        } else {
            visualGrid.addView(imageCard, fullWidth(0));
            visualGrid.addView(storageCard, fullWidth(12));
            visualGrid.addView(installCard, fullWidth(12));
            visualGrid.addView(bootCard, fullWidth(12));
        }
    }

    private int dp(int value) { return Math.round(value * getResources().getDisplayMetrics().density); }
    private LinearLayout column() {
        LinearLayout result = new LinearLayout(this);
        result.setOrientation(LinearLayout.VERTICAL);
        return result;
    }
    private LinearLayout.LayoutParams fullWidth(int top) {
        LinearLayout.LayoutParams result = new LinearLayout.LayoutParams(-1, -2);
        result.topMargin = dp(top);
        return result;
    }
    private GlassDrawable glass(int radius, int top, int bottom, int shine, int edge) {
        return new GlassDrawable(dp(radius), getResources().getDisplayMetrics().density,
                top, bottom, shine, edge);
    }
    private GlassDrawable panelGlass() {
        return glass(26, 0xB42E4259, 0xDA172338, 0x7CAFDDEE, 0x385F879F);
    }
    private GlassDrawable insetGlass() {
        return glass(17, 0x80152438, 0xC1121C30, 0x5C9DBCD8, 0x37384762);
    }
    private void setDeviceStatus(int text, int color) {
        statusChip.setText(text);
        statusChip.setTextColor(color);
        statusChip.setBackground(glass(24, (color & 0x00FFFFFF) | 0x26000000, 0x5C0F1C2B,
                (color & 0x00FFFFFF) | 0x66000000, 0x354A6980));
    }
    private LinearLayout card(int icon, int title, int subtitle) {
        LinearLayout card = column();
        card.setPadding(dp(20), dp(18), dp(20), dp(18));
        card.setBackground(panelGlass());
        LinearLayout row = new LinearLayout(this);
        row.setGravity(android.view.Gravity.CENTER_VERTICAL);
        card.addView(row, fullWidth(0));
        ImageView mark = new ImageView(this);
        mark.setImageResource(icon);
        mark.setScaleType(ImageView.ScaleType.FIT_CENTER);
        mark.setPadding(dp(8), dp(8), dp(8), dp(8));
        mark.setBackground(glass(13, 0x6A80B9CD, 0x5C263D63, 0xAAAFDDEE, 0x55546D88));
        mark.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO);
        row.addView(mark, new LinearLayout.LayoutParams(dp(36), dp(36)));
        LinearLayout copy = column();
        LinearLayout.LayoutParams copyLayout = new LinearLayout.LayoutParams(0, -2, 1);
        copyLayout.setMarginStart(dp(11));
        row.addView(copy, copyLayout);
        heading(copy, title, 20);
        if (subtitle != 0) label(card, subtitle, 14, DIM, 9);
        return card;
    }
    private void heading(LinearLayout body, int title, int size) {
        TextView view = label(body, title, size, TEXT, 0);
        view.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        view.setAccessibilityHeading(true);
    }
    private TextView label(LinearLayout body, int value, int size, int color, int top) {
        return label(body, getString(value), size, color, top);
    }
    private TextView label(LinearLayout body, String value, int size, int color, int top) {
        TextView view = new TextView(this);
        view.setTextSize(size);
        view.setTextColor(color);
        view.setText(value);
        body.addView(view, fullWidth(top));
        if (value.isEmpty()) view.setVisibility(View.GONE);
        return view;
    }
    private void showText(TextView view, CharSequence text) {
        view.setText(text);
        view.setVisibility(text.length() == 0 ? View.GONE : View.VISIBLE);
    }
    private ColorStateList buttonText(boolean primary, int color) {
        return new ColorStateList(new int[][] { {-android.R.attr.state_enabled}, {} },
                new int[]{0xFFBECADA, primary ? INK : color});
    }
    private Button button(LinearLayout body, int text, boolean primary, Runnable action) {
        Button view = new Button(this);
        view.setText(text);
        view.setTextSize(14);
        view.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL));
        view.setAllCaps(false);
        view.setMinHeight(dp(48));
        view.setPadding(dp(14), dp(8), dp(14), dp(8));
        view.setTextColor(buttonText(primary, TEXT));
        view.setStateListAnimator(null);
        view.setBackgroundTintList(null);
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{-android.R.attr.state_enabled},
                glass(24, 0x60334459, 0x70151F31, 0x47597187, 0x31394B63));
        states.addState(new int[]{android.R.attr.state_focused}, primary
                ? glass(24, 0xFFF4FFFF, 0xFF9FD7F6, 0xFFFFFFFF, 0xFFCDEFFA)
                : glass(24, 0xDA35596E, 0xE5213650, 0xFFB9F3FF, 0xCC75C5EC));
        states.addState(new int[]{}, primary
                ? glass(24, 0xFFDBFAFF, 0xFF85BCD7, 0xFFFFFFFF, 0xC98FD7EA)
                : glass(24, 0xA6374B62, 0xBB1E2A40, 0x7CBCE9F7, 0x405B8BA4));
        view.setBackground(new RippleDrawable(
                ColorStateList.valueOf(primary ? 0x33204664 : 0x47C2EAFF), states,
                glass(24, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF, 0xFFFFFFFF)));
        view.setOnClickListener(v -> action.run());
        body.addView(view, fullWidth(9));
        return view;
    }
    private void copy(String title, String text, int confirmation) {
        ClipboardManager clipboard = (ClipboardManager) getSystemService(CLIPBOARD_SERVICE);
        clipboard.setPrimaryClip(ClipData.newPlainText(title, text));
        if (android.os.Build.VERSION.SDK_INT < 33) Toast.makeText(this, confirmation, Toast.LENGTH_SHORT).show();
    }
    private void toggleLogs(boolean open) {
        logPanel.setVisibility(open ? View.VISIBLE : View.GONE);
        logToggle.setText(open ? R.string.hide_details : R.string.show_details);
        if (open) logPanel.requestRectangleOnScreen(new android.graphics.Rect(0, 0, logPanel.getWidth(), dp(90)), false);
    }
    private void setChosen(long gb) {
        chosenGb = gb;
        storageValue.setText(gb >= MIN_GB ? getString(R.string.storage_amount, gb) : getString(R.string.value_unavailable));
        if (dataBar != null) dataBar.setStateDescription(gb >= MIN_GB ? storageValue.getText() : null);
        if (storageChart != null) storageChart.invalidate();
    }

    private final class StorageBar extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        StorageBar() { super(MainActivity.this); setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_NO); }
        @Override protected void onDraw(Canvas canvas) {
            long image = selected == null ? 0 : selected.size;
            double total = androidFree + (double) existingDsu;
            if (total <= 0) return;
            float width = getWidth(), height = getHeight();
            paint.setColor(TRACK);
            canvas.drawRoundRect(0, 0, width, height, height / 2, height / 2, paint);
            float androidEnd = (float) Math.min(width, width * reserveBytes / total);
            float imageEnd = (float) Math.min(width, width * (reserveBytes + (double) image) / total);
            float dataEnd = (float) Math.min(width, width * (reserveBytes + (double) image + chosenGb * GIB) / total);
            if (androidEnd > 0) {
                paint.setColor(0xFF8797C1);
                canvas.drawRoundRect(0, 0, androidEnd, height, height / 2, height / 2, paint);
            }
            if (imageEnd > androidEnd) {
                paint.setColor(MINT);
                canvas.drawRoundRect(androidEnd, 0, imageEnd, height, height / 2, height / 2, paint);
            }
            if (dataEnd > imageEnd) {
                paint.setColor(ACCENT);
                canvas.drawRoundRect(imageEnd, 0, dataEnd, height, height / 2, height / 2, paint);
            }
        }
    }

    private final class PhaseBar extends View {
        private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG);
        private int value;
        private boolean pending;
        private Shader fill;
        PhaseBar() { super(MainActivity.this); }
        void update(int progress, boolean indeterminate) {
            value = Math.max(0, Math.min(1000, progress));
            pending = indeterminate;
            setContentDescription(indeterminate ? getString(R.string.progress_pending) : getString(R.string.progress_percent, value / 10));
            invalidate();
        }
        @Override public void onInitializeAccessibilityNodeInfo(android.view.accessibility.AccessibilityNodeInfo info) {
            super.onInitializeAccessibilityNodeInfo(info);
            info.setClassName(android.widget.ProgressBar.class.getName());
            if (!pending) info.setRangeInfo(android.view.accessibility.AccessibilityNodeInfo.RangeInfo.obtain(
                    android.view.accessibility.AccessibilityNodeInfo.RangeInfo.RANGE_TYPE_INT, 0, 100, value / 10));
        }
        @Override protected void onSizeChanged(int w, int h, int oldWidth, int oldHeight) {
            fill = w > 0 && h > 0 ? new LinearGradient(0, 0, w, h, ACCENT, MINT,
                    Shader.TileMode.CLAMP) : null;
        }
        @Override protected void onDraw(Canvas canvas) {
            float height = getHeight(), radius = height / 2f;
            paint.setShader(null);
            paint.setColor(TRACK);
            canvas.drawRoundRect(0, 0, getWidth(), height, radius, radius, paint);
            paint.setShader(fill);
            paint.setAlpha(255);
            if (pending) {
                if (!android.animation.ValueAnimator.areAnimatorsEnabled()) {
                    canvas.drawRoundRect(0, 0, getWidth() * .28f, height, radius, radius, paint);
                    return;
                }
                float x = ((android.os.SystemClock.uptimeMillis() % 1600) / 1600f) * getWidth() * 1.28f - getWidth() * .28f;
                canvas.drawRoundRect(Math.max(0, x), 0, Math.min(getWidth(), x + getWidth() * .28f), height, radius, radius, paint);
                postInvalidateOnAnimation();
            } else canvas.drawRoundRect(0, 0, getWidth() * value / 1000f, height, radius, radius, paint);
        }
    }
    private void confirm(int title, int message, int positive, Runnable action) {
        confirm(title, getString(message), positive, action);
    }
    private void confirm(int title, CharSequence message, int positive, Runnable action) {
        AlertDialog dialog = new AlertDialog.Builder(this, R.style.InstallerDialog).setTitle(title).setMessage(message)
                .setNegativeButton(R.string.cancel, null)
                .setPositiveButton(positive, (d, w) -> action.run()).create();
        dialog.show();
        android.view.Window window = dialog.getWindow();
        if (window != null) {
            window.setBackgroundDrawable(new InsetDrawable(
                    glass(28, 0xFA30475B, 0xFD1C263E, 0x99BFE6F4, 0x4E6489AC), dp(14)));
            window.setDimAmount(.58f);
        }
        dialog.getButton(AlertDialog.BUTTON_POSITIVE).setTextColor(
                positive == R.string.remove_action || positive == R.string.replace_action ? RED : ACCENT);
        dialog.getButton(AlertDialog.BUTTON_NEGATIVE).setTextColor(DIM);
    }
    private void confirmInstallation() {
        if (!canInstall()) return;
        boolean replace = installed || existingDsu > 0;
        int action = replace ? R.string.replace_action : R.string.install;
        confirm(action, getString(R.string.install_plan, chosenGb) + "\n\n"
                + getString(replace ? R.string.install_confirm : R.string.install_new_confirm), action, () -> startInstall(replace));
    }
    private boolean canInstall() {
        return trusted && !busy && !cleanupRequired && selected != null && spaceReady && chosenGb >= MIN_GB && chosenGb <= maxGb;
    }
    private boolean canUpdateSystem() {
        return trusted && !busy && !cleanupRequired && installed && selected != null;
    }
    private void controls() {
        retry.setEnabled(!busy);
        retry.setVisibility(!trusted && !busy ? View.VISIBLE : View.GONE);
        dataBar.setEnabled(trusted && !busy && spaceReady && selected != null && maxGb > MIN_GB);
        pick.setEnabled(trusted && !busy);
        pick.setText(selected == null ? R.string.pick : R.string.change_image);
        boolean replacing = installed || existingDsu > 0;
        boolean activeInstall = job == Job.INSTALL || job == Job.UPDATE;
        updateSystem.setEnabled(canUpdateSystem());
        updateSystem.setVisibility(installed && !activeInstall ? View.VISIBLE : View.GONE);
        install.setText(replacing ? R.string.replace_action : R.string.install);
        install.setEnabled(canInstall());
        install.setVisibility(activeInstall ? View.GONE : View.VISIBLE);
        cancel.setVisibility(activeInstall ? View.VISIBLE : View.GONE);
        cancelValidation.setVisibility(job == Job.VALIDATE ? View.VISIBLE : View.GONE);
        cancel.setEnabled(allowCancel && !cancelled);
        cancelValidation.setEnabled(allowCancel && !cancelled);
        refreshStorage.setVisibility(trusted && selected != null && !spaceReady ? View.VISIBLE : View.GONE);
        refreshStorage.setEnabled(!busy && !refreshingStorage);
        workContent.setVisibility(activeInstall ? View.VISIBLE : View.GONE);
        installDetails.setVisibility(installError.getText().length() > 0 ? View.VISIBLE : View.GONE);
        bootNoPc.setEnabled(trusted && !busy && installed && !cleanupRequired);
        reboot.setEnabled(trusted && !busy && installed && !cleanupRequired);
        bootReport.setVisibility(trusted ? View.VISIBLE : View.GONE);
        bootReport.setEnabled(trusted && !busy);
        remove.setEnabled(trusted && !busy);
        remove.setVisibility(trusted && !activeInstall ? View.VISIBLE : View.GONE);
        bootContent.setVisibility(installed && !cleanupRequired ? View.VISIBLE : View.GONE);
        bootHeading.setText(job == Job.AB_BOOT ? R.string.ab_boot_running : job == Job.REBOOT ? R.string.boot_restarting : job == Job.REMOVE ? R.string.step_wipe
                : cleanupRequired ? R.string.boot_cleanup : installed ? R.string.boot_ready : R.string.boot_waiting);
        copyCommand.setEnabled(!busy);
        installHint.setText(activeInstall ? R.string.install_keep_open : cleanupRequired ? R.string.boot_cleanup
                : !trusted ? R.string.install_wait_device : selected == null ? R.string.install_wait_image
                : !spaceReady ? (refreshingStorage ? R.string.space_unknown : R.string.storage_check_failed)
                : maxGb < MIN_GB ? R.string.install_wait_space
                : replacing ? R.string.install_replace_hint : R.string.install_ready_hint);
    }
    private void setJob(Job next) {
        job = next;
        busy = next != Job.IDLE;
        if (!busy) allowCancel = false;
        if (next == Job.INSTALL || next == Job.UPDATE || next == Job.AB_BOOT) getWindow().addFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        else getWindow().clearFlags(WindowManager.LayoutParams.FLAG_KEEP_SCREEN_ON);
        controls();
    }
    private void cancelCurrentTask() {
        if (requestCancel()) {
            cancel.setEnabled(false);
            cancelValidation.setEnabled(false);
            if (job == Job.INSTALL || job == Job.UPDATE) {
                phaseLabel.setText(R.string.cancelling);
                showText(retryNotice, "");
            } else {
                showText(imageNote, getString(R.string.validation_stopping));
            }
        }
    }

    private void checkRoot() {
        trusted = false;
        cancelled = false;
        setDeviceStatus(R.string.checking, ACCENT);
        showText(compatibilityNote, "");
        setJob(Job.CHECK);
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
                boolean present = InstallPolicy.isInstalled(command("gsi_tool status", 15000, true).require());
                runOnUiThread(() -> {
                    trusted = true;
                    installed = present;
                    setDeviceStatus(R.string.ready, MINT);
                    refreshSpace();
                });
            } catch (Exception e) { showError(e); }
            finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> {
                    setJob(Job.IDLE);
                    if (trusted && !destroyed && pendingImage != null) {
                        Uri imageUri = pendingImage;
                        pendingImage = null;
                        validateImage(imageUri);
                    }
                });
            }
        });
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        if (result != RESULT_OK || data == null || data.getData() == null) return;
        Uri uri = data.getData();
        if (request == PICK) {
            if (job == Job.CHECK || !trusted) pendingImage = uri;
            else if (!busy) validateImage(uri);
        } else if (request == PICK_BOOT) {
            if (trusted && !busy && installed && !cleanupRequired) prepareAbBoot(uri);
        }
    }

    private void validateImage(Uri uri) {
        imageNote.setTextColor(DIM);
        showText(imageNote, getString(R.string.reading));
        cancelled = false;
        allowCancel = true;
        synchronized (processLock) { cancellationOpen = true; }
        setJob(Job.VALIDATE);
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
                    details.setText(info.name);
                    imageMeta.setText(getString(R.string.image_summary, info.size / (double) GIB));
                    if (info.version != null && !info.version.equals(getString(R.string.unknown)))
                        imageMeta.append("  ·  " + info.version);
                    imageNote.setTextColor(MINT);
                    showText(imageNote, getString(R.string.image_validated));
                    showText(installError, "");
                    if (!cleanupRequired) showText(installNotice, "");
                    refreshSpace();
                });
            } catch (Exception error) {
                boolean stopped = cancelled || error instanceof CancellationException;
                if (!stopped) log("Image validation: " + error.getMessage() + "\n");
                runOnUiThread(() -> {
                    imageNote.setTextColor(stopped ? DIM : RED);
                    String message = stopped ? getString(R.string.validation_cancelled) : String.valueOf(error.getMessage());
                    if (selected != null) message += "\n" + getString(R.string.image_kept);
                    showText(imageNote, message);
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setJob(Job.IDLE));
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

    private void startInstall(boolean replaceConfirmed) {
        if (!canInstall()) return;
        PackageInfo info = selected;
        final long requestedGb = chosenGb;
        cancelled = false;
        showText(retryNotice, "");
        showText(installNotice, "");
        showText(installError, "");
        showText(phaseLabel, getString(R.string.install_preflight));
        showText(percent, "");
        showText(progressText, "");
        progress.update(0, true);
        allowCancel = true;
        synchronized (processLock) { cancellationOpen = true; }
        setJob(Job.INSTALL);
        worker.execute(() -> {
            boolean touchedDsu = false;
            boolean complete = false;
            try {
                try (InputStream source = image(info)) {
                    if (source.read() == -1) throw new IOException(getString(R.string.changed));
                }
                long free = new StatFs("/data").getAvailableBytes();
                final long reserve = androidReserve();
                if (InstallPolicy.maxUserdata(free, existingDsu, info.size, reserve, false) < MIN_GB)
                    throw new IOException(getString(R.string.no_space));
                boolean present = InstallPolicy.isInstalled(command("gsi_tool status", 15000, true).require());
                if (present && !replaceConfirmed) {
                    runOnUiThread(() -> installed = true);
                    throw new IOException(getString(R.string.install_reconfirm));
                }
                checkCancelled();
                phase(0, getString(R.string.step_wipe), true);
                Process wipe = start(WIPE, true, true);
                touchedDsu = true;
                runOnUiThread(() -> { installed = false; existingDsu = 0; controls(); });
                awaitCommand(wipe, WIPE, 120000, true).require();
                long granted = Math.min(requestedGb, InstallPolicy.maxUserdata(
                        new StatFs("/data").getAvailableBytes(), 0, info.size, reserve, false));
                if (granted < MIN_GB) throw new IOException(getString(R.string.no_space));
                boolean useFile = false;
                while (true) {
                    checkCancelled();
                    phase(1, getString(R.string.trying_size, granted), true);
                    String installCommand = InstallPolicy.command(info.size, granted, false, TEMP);
                    stagedInstall = useFile;
                    Result result = useFile
                            ? command(InstallPolicy.command(info.size, granted, true, TEMP), 7200000, true)
                            : pipe(info, installCommand, true);
                    if (result.code == 0) break;
                    if (!result.sourceFailure && InstallPolicy.spaceRefusal(result.allOutput())) {
                        long next = InstallPolicy.smaller(granted);
                        if (next == 0) throw new IOException(getString(R.string.allocation_failed, granted, InstallPolicy.failureSummary(result.allOutput())));
                        command(WIPE, 120000, true).require();
                        String message = getString(R.string.allocation_retry, granted, next);
                        log(message + "\n");
                        runOnUiThread(() -> showText(retryNotice, message));
                        granted = next;
                        continue;
                    }
                    result.logFailure();
                    if (useFile || result.sourceFailure) {
                        result.require();
                        throw new IOException(result.allOutput());
                    }
                    checkCancelled();
                    command(WIPE, 120000, true).require();
                    command("rm -f " + TEMP, 15000, true).require();
                    granted = Math.min(granted, InstallPolicy.maxUserdata(
                            new StatFs("/data").getAvailableBytes(), 0, info.size, reserve, true));
                    if (granted < MIN_GB) throw new IOException(getString(R.string.no_fallback_space));
                    runOnUiThread(() -> showText(retryNotice, getString(R.string.fallback)));
                    phase(4, getString(R.string.step_stage), false);
                    pipe(info, "umask 077; cat > " + TEMP, false).require();
                    useFile = true;
                }
                checkCancelled();
                stagedInstall = false;
                phase(3, getString(R.string.step_finish), true);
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
                log(finalStatus + "\n");
                runOnUiThread(() -> {
                    installed = true;
                    installNotice.setTextColor(MINT);
                    showText(installNotice, getString(R.string.install_success, actualGb));
                    showText(retryNotice, "");
                    refreshSpace();
                });
            } catch (Exception failure) {
                boolean stopped;
                synchronized (processLock) {
                    cancellationOpen = false;
                    stopped = cancelled || failure instanceof CancellationException;
                }
                runOnUiThread(() -> { allowCancel = false; controls(); });
                currentPhase = 0;
                stagedInstall = false;
                String cleanup = "";
                if (touchedDsu) {
                    phase(0, getString(R.string.step_cleanup), true);
                    try {
                        commandUncancelled(WIPE, 120000).require();
                        String status = commandUncancelled("gsi_tool status", 15000).require();
                        if (InstallPolicy.isInstalled(status)) throw new IOException(getString(R.string.removal_unconfirmed));
                        log(status + "\n");
                    } catch (Exception e) { cleanup += "\nDSU cleanup failed: " + e.getMessage(); }
                    try { commandUncancelled("rm -f " + TEMP, 15000).require(); }
                    catch (Exception e) { cleanup += "\nTemporary file cleanup failed: " + e.getMessage(); }
                }
                boolean needsCleanup = !cleanup.isEmpty();
                int outcome = !touchedDsu ? R.string.install_old_kept
                        : needsCleanup ? R.string.install_cleanup_failed : R.string.install_cleaned;
                String reason = stopped ? "" : InstallPolicy.failureSummary(String.valueOf(failure.getMessage()));
                log((stopped ? "Installation cancelled" : "Installation failed: " + failure.getMessage())
                        + "\n" + getString(outcome) + cleanup + "\n");
                runOnUiThread(() -> {
                    cleanupRequired = needsCleanup;
                    installNotice.setTextColor(stopped ? GOLD : RED);
                    showText(installNotice, getString(stopped ? R.string.install_cancelled : R.string.install_failed));
                    showText(installError, reason.isEmpty() ? getString(outcome) : getString(outcome) + "\n" + reason);
                    showText(retryNotice, "");
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
                final boolean success = complete;
                runOnUiThread(() -> {
                    if (!success) refreshSpace();
                    setJob(Job.IDLE);
                });
            }
        });
    }

    private static final class UpdateTarget {
        final String slot;
        final DsuUpdate.Plan plan;
        UpdateTarget(String slot, DsuUpdate.Plan plan) {
            this.slot = slot;
            this.plan = plan;
        }
    }

    private UpdateTarget resolveUpdatePlan(PackageInfo info, String expectedSlot) throws IOException, InterruptedException {
        String status = command("gsi_tool status", 15000, true).require();
        if (!InstallPolicy.isInstalled(status)) {
            throw new IOException(getString(R.string.dsu_update_not_installed));
        }
        String slot = expectedSlot;
        if (slot == null) {
            String active = command("cat /metadata/gsi/dsu/active 2>/dev/null || true", 15000, true).require();
            String listing = command("ls -1 /metadata/gsi/dsu/*/lp_metadata 2>/dev/null || true", 15000, true).require();
            slot = DsuUpdate.resolveActiveSlot(active, listing);
        }
        byte[] rawMeta = readRootFile(DsuUpdate.lpMetadataPath(slot), 1024 * 1024);
        DsuUpdate.Metadata meta = DsuUpdate.parseLpMetadata(rawMeta);
        long actualDevSize = Long.parseLong(
                command("blockdev --getsize64 " + DsuUpdate.USERDATA_DEVICE, 15000, true).require().trim());
        DsuUpdate.verifyDeviceSize(actualDevSize, meta.devSize);
        if (info.size > meta.systemSize) {
            throw new IOException(getString(R.string.dsu_update_too_large,
                    info.size / (double) GIB, meta.systemSize / (double) GIB));
        }
        DsuUpdate.Plan plan = DsuUpdate.buildPlan(meta, info.size);
        long free = new StatFs("/data").getAvailableBytes();
        if (free < info.size + (64L << 20)) {
            throw new IOException(getString(R.string.dsu_update_no_space));
        }
        return new UpdateTarget(slot, plan);
    }

    private void prepareSystemUpdate() {
        if (!canUpdateSystem()) return;
        PackageInfo info = selected;
        cancelled = false;
        setJob(Job.UPDATE_CHECK);
        installNotice.setTextColor(DIM);
        showText(installNotice, getString(R.string.dsu_update_checking));
        showText(installError, "");
        worker.execute(() -> {
            try {
                try (InputStream source = image(info)) {
                    if (source.read() == -1) throw new IOException(getString(R.string.changed));
                }
                UpdateTarget target = resolveUpdatePlan(info, null);
                runOnUiThread(() -> {
                    setJob(Job.IDLE);
                    showText(installNotice, "");
                    if (destroyed || isFinishing() || selected != info) return;
                    confirm(R.string.update_system,
                            getString(R.string.dsu_update_confirm, info.name,
                                    info.size / (double) GIB,
                                    target.plan.existingSystemSize / (double) GIB,
                                    target.plan.userdataSize / (double) GIB),
                            R.string.dsu_update_confirm_action,
                            () -> executeSystemUpdate(info, target.slot));
                });
            } catch (Exception error) {
                log("DSU update check: " + error.getMessage() + "\n");
                runOnUiThread(() -> {
                    installNotice.setTextColor(RED);
                    showText(installNotice, getString(R.string.dsu_update_failed));
                    showText(installError, String.valueOf(error.getMessage()));
                    setJob(Job.IDLE);
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
            }
        });
    }

    private void executeSystemUpdate(PackageInfo info, String slot) {
        if (!canUpdateSystem() || selected != info) return;
        cancelled = false;
        showText(retryNotice, "");
        showText(installNotice, "");
        showText(installError, "");
        showText(phaseLabel, getString(R.string.install_preflight));
        showText(percent, "");
        showText(progressText, "");
        progress.update(0, true);
        allowCancel = true;
        synchronized (processLock) { cancellationOpen = true; }
        setJob(Job.UPDATE);
        worker.execute(() -> {
            boolean touchedSystem = false;
            boolean complete = false;
            try {
                UpdateTarget target = resolveUpdatePlan(info, slot);
                checkCancelled();
                phase(4, getString(R.string.step_stage), false);
                command("rm -f " + TEMP, 15000, true).require();
                pipe(info, "umask 077; cat > " + TEMP, false).require();
                long stagedSize = Long.parseLong(command("stat -c %s " + TEMP, 15000, true).require().trim());
                if (stagedSize != info.size) throw new IOException(getString(R.string.changed));
                synchronized (processLock) {
                    checkCancelled();
                    cancellationOpen = false;
                }
                runOnUiThread(() -> { allowCancel = false; controls(); });
                phase(2, getString(R.string.dsu_update_writing), false);
                touchedSystem = true;
                long writtenBytes = 0;
                long started = android.os.SystemClock.elapsedRealtime();
                for (DsuUpdate.WriteOp op : target.plan.writes) {
                    commandUncancelled(DsuUpdate.writeExtentCommand(TEMP, op), 7200000).require();
                    writtenBytes += op.countBlocks * DsuUpdate.BLOCK_SIZE;
                    transferProgress(writtenBytes, info.size, started);
                }
                phase(3, getString(R.string.step_finish), true);
                commandUncancelled("rm -f " + TEMP, 15000).require();
                commandUncancelled("gsi_tool disable", 30000);
                String finalStatus = commandUncancelled("gsi_tool status", 15000).require();
                if (!InstallPolicy.isInstalled(finalStatus)) {
                    throw new IOException("gsid did not confirm an installed image: " + finalStatus);
                }
                complete = true;
                log("DSU in-place update complete (slot " + target.slot + ", userdata_gsi preserved)\n" + finalStatus + "\n");
                runOnUiThread(() -> {
                    installed = true;
                    installNotice.setTextColor(MINT);
                    showText(installNotice, getString(R.string.dsu_update_success));
                    showText(retryNotice, "");
                    refreshSpace();
                });
            } catch (Exception failure) {
                boolean stopped;
                synchronized (processLock) {
                    cancellationOpen = false;
                    stopped = cancelled || failure instanceof CancellationException;
                }
                runOnUiThread(() -> { allowCancel = false; controls(); });
                currentPhase = 0;
                try { commandUncancelled("rm -f " + TEMP, 15000); }
                catch (Exception ignored) { }
                String reason = stopped ? "" : InstallPolicy.failureSummary(String.valueOf(failure.getMessage()));
                String note = !touchedSystem ? getString(R.string.install_old_kept) : "";
                log((stopped ? "System update cancelled" : "System update failed: " + failure.getMessage())
                        + (note.isEmpty() ? "" : "\n" + note) + "\n");
                runOnUiThread(() -> {
                    installNotice.setTextColor(stopped ? GOLD : RED);
                    showText(installNotice, getString(stopped ? R.string.dsu_update_cancelled : R.string.dsu_update_failed));
                    String errText = note.isEmpty() ? reason : (reason.isEmpty() ? note : note + "\n" + reason);
                    showText(installError, errText);
                    showText(retryNotice, "");
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
                final boolean success = complete;
                runOnUiThread(() -> {
                    if (!success) refreshSpace();
                    setJob(Job.IDLE);
                });
            }
        });
    }

    private byte[] readRootFile(String path, int maxBytes) throws IOException, InterruptedException {
        Process process = start("cat \"" + path + "\"", true, true);
        ProcessOutput err = new ProcessOutput(process.getErrorStream(), this::outputLine);
        Thread stderr = new Thread(err, "meta-read-err");
        stderr.start();
        ByteArrayOutputStream baos = new ByteArrayOutputStream();
        try {
            process.getOutputStream().close();
            try (InputStream in = process.getInputStream()) {
                byte[] buf = new byte[8192];
                int n;
                while ((n = in.read(buf)) != -1) {
                    checkCancelled();
                    if (baos.size() + n > maxBytes) throw new IOException("metadata file exceeds limit: " + path);
                    baos.write(buf, 0, n);
                }
            }
            if (!process.waitFor(30000, TimeUnit.MILLISECONDS)) throw new IOException("metadata read timed out: " + path);
            stderr.join();
            checkCancelled();
            if (process.exitValue() != 0) {
                throw new IOException("could not read " + path + ": " + InstallPolicy.failureSummary(err.text()));
            }
            byte[] data = baos.toByteArray();
            if (data.length == 0) throw new IOException("empty metadata file: " + path);
            return data;
        } finally {
            process.destroyForcibly();
            process.getErrorStream().close();
            synchronized (processLock) { if (activeProcess == process) activeProcess = null; }
        }
    }

    private void refreshSpace() {
        if (!trusted || destroyed) return;
        spaceReady = false;
        refreshingStorage = true;
        storageChart.setVisibility(View.GONE);
        showText(storageBreakdown, "");
        showText(spaceInfo, "");
        storageRange.setText(R.string.space_unknown);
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
                    androidFree = free;
                    reserveBytes = reserve;
                    maxGb = max;
                    spaceReady = true;
                    refreshingStorage = false;
                    storageChart.setVisibility(View.VISIBLE);
                    showText(storageBreakdown, getString(R.string.storage_breakdown,
                            free / (double) GIB, reserve / (double) GIB, image / (double) GIB));
                    long choice = info == null ? 0 : InstallPolicy.chosenUserdata(preferredGb, max);
                    dataBar.setMax((int) Math.max(0, max - MIN_GB));
                    dataBar.setProgress((int) Math.max(0, choice - MIN_GB));
                    setChosen(choice);
                    storageRange.setText(info == null ? getString(R.string.storage_pick_first)
                            : max >= MIN_GB ? getString(R.string.storage_range, MIN_GB, max)
                            : getString(R.string.install_wait_space));
                    showText(spaceInfo, info == null ? "" : existing > 0
                            ? getString(R.string.storage_reclaim, existing / (double) GIB)
                            : getString(R.string.storage_retry_note));
                    controls();
                });
            } catch (Exception error) {
                log("Storage check: " + error.getMessage() + "\n");
                runOnUiThread(() -> {
                    if (selected != info) return;
                    refreshingStorage = false;
                    setChosen(0);
                    storageRange.setText(R.string.storage_check_failed);
                    showText(spaceInfo, String.valueOf(error.getMessage()));
                    controls();
                });
            }
        });
    }
    private void phase(int phase, String name, boolean pending) {
        currentPhase = phase;
        phaseStarted = android.os.SystemClock.elapsedRealtime();
        log("Phase: " + name + "\n");
        runOnUiThread(() -> {
            showText(phaseLabel, name);
            progress.update(0, pending);
            showText(percent, pending ? "" : getString(R.string.progress_percent, 0));
            showText(progressText, pending ? getString(R.string.progress_pending) : "");
        });
    }
    private void transferProgress(long bytes, long total, long started) {
        long elapsed = Math.max(1, android.os.SystemClock.elapsedRealtime() - started);
        double rate = bytes * 1000.0 / elapsed;
        long eta = rate > 0 ? (long) ((total - bytes) / rate) : -1;
        runOnUiThread(() -> {
            if (cancelled) return;
            progress.update((int) (1000.0 * bytes / total), false);
            showText(percent, getString(R.string.progress_percent, (int) (100.0 * bytes / total)));
            showText(progressText, getString(R.string.transfer_details, bytes / (double) GIB, total / (double) GIB,
                    rate / 1_000_000.0, eta < 0 ? "—" : String.format(Locale.getDefault(), "%d:%02d", eta / 60, eta % 60)));
        });
    }
    private void outputLine(String line) {
        line = InstallPolicy.cleanOutput(line);
        log(line + "\n");
        if (cancelled) return;
        int allocation = InstallPolicy.allocationPercent(line);
        if (allocation >= 0 && currentPhase == 1) {
            runOnUiThread(() -> {
                if (cancelled) return;
                progress.update(allocation * 10, false);
                showText(percent, getString(R.string.progress_percent, allocation));
                showText(progressText, getString(R.string.step_userdata));
            });
        }
        if (stagedInstall && allocation == 100 && currentPhase == 1)
            phase(2, getString(R.string.step_write), true);
        int writing = InstallPolicy.systemPercent(line);
        if (stagedInstall && writing >= 0 && (currentPhase == 1 || currentPhase == 2)) {
            if (currentPhase != 2) phase(2, getString(R.string.step_write), false);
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
                            if (installing) phase(2, getString(R.string.step_write), false);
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
    private void showBootReport() {
        if (busy || !trusted) return;
        cancelled = false;
        setJob(Job.BOOT_REPORT);
        worker.execute(() -> {
            String report;
            try {
                report = command(BOOT_REPORT, 10000, true).require().trim();
            } catch (Exception error) {
                log("Boot compatibility: " + error.getMessage() + "\n");
                report = getString(R.string.boot_report_failed);
            }
            String details = report;
            runOnUiThread(() -> {
                if (destroyed || isFinishing()) return;
                setJob(Job.IDLE);
                String message = getString(R.string.boot_report_summary) + "\n\n" + details;
                new AlertDialog.Builder(this, R.style.InstallerDialog)
                        .setTitle(R.string.boot_report)
                        .setMessage(message)
                        .setNegativeButton(android.R.string.ok, null)
                        .setPositiveButton(R.string.boot_report_copy, (dialog, which) ->
                                copy(getString(R.string.boot_report), details, R.string.boot_report_copied))
                        .show();
            });
        });
    }
    private void prepareAbBoot(Uri uri) {
        if (busy || !trusted || !installed || cleanupRequired) return;
        cancelled = false;
        setJob(Job.AB_BOOT);
        installNotice.setTextColor(DIM);
        showText(installNotice, getString(R.string.ab_boot_checking));
        showText(installError, "");
        worker.execute(() -> {
            try {
                String name = null;
                try (Cursor cursor = getContentResolver().query(uri,
                        new String[]{OpenableColumns.DISPLAY_NAME}, null, null, null)) {
                    if (cursor != null && cursor.moveToFirst()) name = cursor.getString(0);
                }
                if (name == null || name.isEmpty()) name = "hakios.img";
                String device = command("getprop ro.product.device", 10000, false).require().trim();
                if (!"nabu".equals(device)) throw new IOException(getString(R.string.unsupported, device));
                byte[] magic = new byte[8];
                int got = 0;
                try (InputStream in = open(uri)) {
                    while (got < magic.length) {
                        int n = in.read(magic, got, magic.length - got);
                        if (n == -1) break;
                        got += n;
                    }
                }
                if (got < magic.length || !AbSlotBoot.hasAndroidBootMagic(magic)) {
                    throw new IOException(getString(R.string.ab_boot_bad_magic));
                }
                String activeSuffix = command("getprop ro.boot.slot_suffix", 10000, false).require().trim();
                String targetSuffix = AbSlotBoot.inactiveSuffix(activeSuffix);
                String displayName = name;
                runOnUiThread(() -> {
                    setJob(Job.IDLE);
                    showText(installNotice, "");
                    if (destroyed || isFinishing()) return;
                    confirm(R.string.ab_boot,
                            getString(R.string.ab_boot_confirm, displayName, "boot" + targetSuffix, "boot" + activeSuffix),
                            R.string.ab_boot_confirm_action, () -> executeAbBoot(uri));
                });
            } catch (Exception error) {
                log("A/B boot check: " + error.getMessage() + "\n");
                runOnUiThread(() -> {
                    installNotice.setTextColor(RED);
                    showText(installNotice, getString(R.string.ab_boot_failed));
                    showText(installError, String.valueOf(error.getMessage()));
                    setJob(Job.IDLE);
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
            }
        });
    }
    private void executeAbBoot(Uri uri) {
        if (busy || !trusted || !installed || cleanupRequired) return;
        cancelled = false;
        setJob(Job.AB_BOOT);
        installNotice.setTextColor(DIM);
        showText(installNotice, getString(R.string.ab_boot_running));
        showText(installError, "");
        worker.execute(() -> {
            try {
                String device = command("getprop ro.product.device", 10000, false).require().trim();
                if (!"nabu".equals(device)) throw new IOException(getString(R.string.unsupported, device));
                String activeSuffix = command("getprop ro.boot.slot_suffix", 10000, false).require().trim();
                String targetSuffix = AbSlotBoot.inactiveSuffix(activeSuffix);
                if (activeSuffix.equals(targetSuffix)) throw new IOException("active and target slots match");

                String resolveScript =
                        "by_name=''; "
                        + "for dir in /dev/block/by-name /dev/block/bootdevice/by-name /dev/block/platform/soc/1d84000.ufshc/by-name; do "
                        + "if [ -b \"$dir/boot_a\" ] && [ -b \"$dir/boot_b\" ]; then by_name=\"$dir\"; break; fi; "
                        + "done; "
                        + "[ -n \"$by_name\" ] || { echo 'boot_a/boot_b block devices not found' >&2; exit 1; }; "
                        + "active_dev=$(readlink -f \"$by_name/boot" + activeSuffix + "\"); "
                        + "target_dev=$(readlink -f \"$by_name/boot" + targetSuffix + "\"); "
                        + "target_xbl=$(readlink -f \"$by_name/xbl" + targetSuffix + "\"); "
                        + "[ -b \"$active_dev\" ] && [ -b \"$target_dev\" ] && [ -b \"$target_xbl\" ] || { echo 'resolved boot/xbl block device missing' >&2; exit 1; }; "
                        + "part_size=$(blockdev --getsize64 \"$target_dev\"); "
                        + "printf '%s\\n%s\\n%s\\n%s\\n' \"$active_dev\" \"$target_dev\" \"$part_size\" \"$target_xbl\"";
                String[] resolved = command(resolveScript, 15000, true).require().trim().split("\\r?\\n");
                if (resolved.length < 4) throw new IOException("failed to resolve boot_a/boot_b/xbl devices");
                String activeDev = resolved[0].trim();
                String targetDev = resolved[1].trim();
                long partSize = Long.parseLong(resolved[2].trim());
                String targetXblDev = resolved[3].trim();
                if (activeDev.equals(targetDev)) throw new IOException("active and target devices match: " + activeDev);
                String bootLunHelper = new java.io.File(getApplicationInfo().nativeLibraryDir, "libhakios_bootlun.so").getAbsolutePath();
                int targetBootLun = AbSlotBoot.bootLunForSuffix(targetSuffix);
                String setBootLunCmd = AbSlotBoot.setBootLunCommand(bootLunHelper, targetXblDev, targetBootLun);
                command("[ -x \"" + bootLunHelper + "\" ]", 10000, true).require();

                String activeLun = AbSlotBoot.resolveLun(activeDev);
                String targetLun = AbSlotBoot.resolveLun(targetDev);
                if (!activeLun.equals(targetLun)) {
                    throw new IOException("active (" + activeDev + ") and target (" + targetDev + ") are not on the same UFS LUN");
                }
                long diskSize = Long.parseLong(command(
                        "[ -b \"" + targetLun + "\" ] && blockdev --getsize64 \"" + targetLun + "\"",
                        15000, true).require().trim());

                commandUncancelled("rm -f " + TEMP_BOOT + " " + TEMP_GPT, 15000);
                stageBootImage(uri, partSize);

                byte[] pri4096 = readRootBytes(AbSlotBoot.readBlockCommand(targetLun, 4096, 1L, 1L), 4096);
                byte[] pri512 = AbSlotBoot.rd64(pri4096, 0) == AbSlotBoot.GPT_SIGNATURE ? null
                        : readRootBytes(AbSlotBoot.readBlockCommand(targetLun, 512, 1L, 1L), 512);
                int blockSize = AbSlotBoot.detectBlockSize(pri512, pri4096);
                byte[] priHdr = blockSize == 4096 ? pri4096 : pri512;
                long lastBlock = diskSize / blockSize - 1L;

                long altLba = AbSlotBoot.rd64(priHdr, 32);
                long priEntLba = AbSlotBoot.rd64(priHdr, 72);
                int entCount = AbSlotBoot.rd32(priHdr, 80);
                int entSize = AbSlotBoot.rd32(priHdr, 84);
                if (entCount <= 0 || entCount > 1024 || entSize < 128 || entSize > 4096) {
                    throw new IOException("invalid GPT entry geometry");
                }
                if (altLba <= 1L || altLba > lastBlock) {
                    throw new IOException("invalid backup GPT LBA");
                }
                byte[] bakHdr = readRootBytes(AbSlotBoot.readBlockCommand(targetLun, blockSize, altLba, 1L), blockSize);
                long bakEntLba = AbSlotBoot.rd64(bakHdr, 72);
                int tableBytes = entCount * entSize;
                int tableBlocks = (tableBytes + blockSize - 1) / blockSize;
                int tableIo = tableBlocks * blockSize;
                if (priEntLba < 2L || priEntLba + tableBlocks - 1L > lastBlock
                        || bakEntLba < 2L || bakEntLba + tableBlocks - 1L > lastBlock) {
                    throw new IOException("invalid GPT entry table LBA");
                }
                byte[] priEnt = readRootBytes(AbSlotBoot.readBlockCommand(targetLun, blockSize, priEntLba, tableBlocks), tableIo);
                byte[] bakEnt = readRootBytes(AbSlotBoot.readBlockCommand(targetLun, blockSize, bakEntLba, tableBlocks), tableIo);
                byte[] origPriHdr = priHdr.clone();
                byte[] origPriEnt = priEnt.clone();
                byte[] origBakHdr = bakHdr.clone();
                byte[] origBakEnt = bakEnt.clone();

                AbSlotBoot.prepareOneShotGpt(priHdr, priEnt, bakHdr, bakEnt, blockSize, lastBlock, activeSuffix);

                commandUncancelled(AbSlotBoot.flashCommand(TEMP_BOOT, targetDev, activeDev), 120000).require();
                writeRootBlocks(targetLun, blockSize, bakEntLba, tableBlocks, bakEnt);
                writeRootBlocks(targetLun, blockSize, altLba, 1, bakHdr);
                writeRootBlocks(targetLun, blockSize, priEntLba, tableBlocks, priEnt);
                writeRootBlocks(targetLun, blockSize, 1L, 1, priHdr);
                try {
                    commandUncancelled(setBootLunCmd, 15000).require();
                } catch (Exception lunErr) {
                    writeRootBlocks(targetLun, blockSize, bakEntLba, tableBlocks, origBakEnt);
                    writeRootBlocks(targetLun, blockSize, altLba, 1, origBakHdr);
                    writeRootBlocks(targetLun, blockSize, priEntLba, tableBlocks, origPriEnt);
                    writeRootBlocks(targetLun, blockSize, 1L, 1, origPriHdr);
                    commandUncancelled("sync", 30000);
                    throw lunErr;
                }
                commandUncancelled("sync", 30000).require();
                log("one-shot A/B boot armed on boot" + targetSuffix + " (boot_lun=" + targetBootLun + "); Android fallback preserved on boot" + activeSuffix + "\n");
                commandUncancelled("rm -f " + TEMP_BOOT + " " + TEMP_GPT, 15000);
                commandUncancelled("reboot", 30000).require();
            } catch (Exception error) {
                log("A/B boot: " + error.getMessage() + "\n");
                runOnUiThread(() -> {
                    installNotice.setTextColor(RED);
                    showText(installNotice, getString(R.string.ab_boot_failed));
                    showText(installError, String.valueOf(error.getMessage()));
                });
            } finally {
                try { commandUncancelled("rm -f " + TEMP_BOOT + " " + TEMP_GPT, 15000); }
                catch (Exception ignored) { }
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setJob(Job.IDLE));
            }
        });
    }
    private void stageBootImage(Uri uri, long partSize) throws IOException, InterruptedException {
        Process process = start("umask 077; cat > " + TEMP_BOOT, true, false);
        ProcessOutput out = new ProcessOutput(process.getInputStream(), this::outputLine);
        ProcessOutput err = new ProcessOutput(process.getErrorStream(), this::outputLine);
        Thread stdout = new Thread(out, "boot-stage-out"), stderr = new Thread(err, "boot-stage-err");
        stdout.start(); stderr.start();
        long total = 0;
        byte[] head = new byte[8];
        int headLen = 0;
        try {
            try (InputStream in = open(uri); OutputStream os = process.getOutputStream()) {
                byte[] buf = new byte[64 * 1024];
                int n;
                while ((n = in.read(buf)) != -1) {
                    if (headLen < head.length) {
                        int take = Math.min(n, head.length - headLen);
                        System.arraycopy(buf, 0, head, headLen, take);
                        headLen += take;
                    }
                    total += n;
                    if (total > partSize) {
                        throw new IOException(getString(R.string.ab_boot_too_large, total, partSize));
                    }
                    os.write(buf, 0, n);
                }
            }
            if (!process.waitFor(120000, TimeUnit.MILLISECONDS)) throw new IOException("staging boot image timed out");
            stdout.join(); stderr.join();
            if (process.exitValue() != 0) {
                throw new IOException("staging boot image failed: " + InstallPolicy.failureSummary(out.text() + "\n" + err.text()));
            }
            if (total <= 0 || headLen < head.length || !AbSlotBoot.hasAndroidBootMagic(head)) {
                throw new IOException(getString(R.string.ab_boot_bad_magic));
            }
        } finally {
            process.destroyForcibly();
            process.getInputStream().close();
            process.getErrorStream().close();
        }
    }
    private byte[] readRootBytes(String shell, int expectedLen) throws IOException, InterruptedException {
        Process process = start(shell, true, false);
        ProcessOutput err = new ProcessOutput(process.getErrorStream(), this::outputLine);
        Thread stderr = new Thread(err, "gpt-read-err");
        stderr.start();
        ByteArrayOutputStream baos = new ByteArrayOutputStream(expectedLen);
        try {
            process.getOutputStream().close();
            try (InputStream in = process.getInputStream()) {
                byte[] buf = new byte[8192];
                int n;
                while ((n = in.read(buf)) != -1) {
                    baos.write(buf, 0, n);
                    if (baos.size() > expectedLen) throw new IOException("unexpected GPT read length");
                }
            }
            if (!process.waitFor(30000, TimeUnit.MILLISECONDS)) throw new IOException("GPT read timed out");
            stderr.join();
            if (process.exitValue() != 0) {
                throw new IOException("GPT read failed: " + InstallPolicy.failureSummary(err.text()));
            }
            byte[] data = baos.toByteArray();
            if (data.length != expectedLen) {
                throw new IOException("short GPT read: " + data.length + " != " + expectedLen);
            }
            return data;
        } finally {
            process.destroyForcibly();
            process.getErrorStream().close();
        }
    }
    private void writeRootBlocks(String lunPath, int blockSize, long lba, int count, byte[] data)
            throws IOException, InterruptedException {
        Process process = start("umask 077; cat > " + TEMP_GPT, true, false);
        ProcessOutput out = new ProcessOutput(process.getInputStream(), this::outputLine);
        ProcessOutput err = new ProcessOutput(process.getErrorStream(), this::outputLine);
        Thread stdout = new Thread(out, "gpt-stage-out"), stderr = new Thread(err, "gpt-stage-err");
        stdout.start(); stderr.start();
        try {
            try (OutputStream os = process.getOutputStream()) {
                os.write(data);
            }
            if (!process.waitFor(30000, TimeUnit.MILLISECONDS)) throw new IOException("GPT stage timed out");
            stdout.join(); stderr.join();
            if (process.exitValue() != 0) {
                throw new IOException("GPT stage failed: " + InstallPolicy.failureSummary(out.text() + "\n" + err.text()));
            }
        } finally {
            process.destroyForcibly();
            process.getInputStream().close();
            process.getErrorStream().close();
        }
        commandUncancelled(AbSlotBoot.writeBlockCommand(TEMP_GPT, lunPath, blockSize, lba, count), 30000).require();
    }
    private void maintenance(boolean boot) {
        if (busy || !trusted || (boot && (!installed || cleanupRequired))) return;
        cancelled = false;
        setJob(boot ? Job.REBOOT : Job.REMOVE);
        if (!boot) {
            installNotice.setTextColor(DIM);
            showText(installNotice, getString(R.string.step_wipe));
            showText(installError, "");
        }
        worker.execute(() -> {
            try {
                command(boot ? "reboot bootloader" : WIPE + "; cleanup_rc=$?; rm -f " + TEMP + "; temp_rc=$?; [ \"$cleanup_rc\" -eq 0 ] && [ \"$temp_rc\" -eq 0 ]", 120000, true).require();
                if (!boot) {
                    String status = command("gsi_tool status", 15000, true).require();
                    if (InstallPolicy.isInstalled(status)) throw new IOException(getString(R.string.removal_unconfirmed));
                    log(status + "\n");
                    runOnUiThread(() -> {
                        installed = false;
                        cleanupRequired = false;
                        installNotice.setTextColor(MINT);
                        showText(installNotice, getString(R.string.remove_success));
                        refreshSpace();
                    });
                }
            } catch (Exception error) {
                log("Maintenance: " + error.getMessage() + "\n");
                runOnUiThread(() -> {
                    if (!boot) cleanupRequired = true;
                    installNotice.setTextColor(RED);
                    showText(installNotice, getString(boot ? R.string.boot_failed : R.string.remove_failed));
                    showText(installError, String.valueOf(error.getMessage()));
                });
            } finally {
                synchronized (processLock) { cancellationOpen = false; }
                runOnUiThread(() -> setJob(Job.IDLE));
            }
        });
    }
    private Process start(String shell, boolean root, boolean cancellable) throws IOException {
        synchronized (processLock) {
            if (cancellable) checkCancelled();
            log((root ? "# " : "$ ") + shell + "\n");
            Process process = Runtime.getRuntime().exec(root
                    ? new String[]{"su", "-c", shell} : new String[]{"sh", "-c", shell});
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
        return awaitCommand(start(shell, root, cancellable), shell, timeout, cancellable);
    }
    private Result awaitCommand(Process process, String shell, long timeout, boolean cancellable)
            throws IOException, InterruptedException {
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
        getWindow().getDecorView().postDelayed(() -> {
            synchronized (sessionLog) {
                int start = Math.max(0, sessionLog.length() - 48000);
                logView.setText((start > 0 ? getString(R.string.earlier_log) + "\n" : "") + sessionLog.substring(start));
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
        if (input != null) new Thread(() -> {
            try { input.close(); } catch (IOException ignored) { }
        }, "cancel-input").start();
        return true;
    }
    private void showError(Exception error) {
        log("Error: " + error.getMessage() + "\n");
        runOnUiThread(() -> {
            setDeviceStatus(R.string.device_failed, RED);
            showText(compatibilityNote, String.valueOf(error.getMessage()));
        });
    }
    @Override public void onBackPressed() {
        if (busy) Toast.makeText(this, allowCancel ? R.string.busy_back : R.string.busy_wait, Toast.LENGTH_SHORT).show();
        else super.onBackPressed();
    }
    @Override public void onDestroy() {
        destroyed = true;
        requestCancel();
        worker.shutdown();
        super.onDestroy();
    }
}
