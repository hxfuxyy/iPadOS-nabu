package org.hakios.installer;

import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.ByteArrayOutputStream;
import java.io.OutputStream;
import java.util.concurrent.CancellationException;
import java.util.concurrent.TimeUnit;
import java.util.function.Consumer;

/** Commands through su, one at a time, and one cancellation for the command and the file being read. */
final class Shell {
    interface Progress { void at(long bytes, long total, long started); }

    private final Object lock = new Object();
    private final Consumer<String> output, log;
    private Process process;
    private InputStream input;
    private boolean open;
    private volatile boolean cancelled;

    Shell(Consumer<String> output, Consumer<String> log) { this.output = output; this.log = log; }

    void begin(boolean cancellable) { synchronized (lock) { cancelled = false; open = cancellable; } }
    void end() { synchronized (lock) { open = false; } }
    boolean cancelled() { return cancelled; }
    boolean cancellable() { synchronized (lock) { return open && !cancelled; } }
    void check() { if (cancelled) throw new CancellationException("Cancelled"); }

    /** Past this point the work is finished whatever the user presses. */
    void commit() { synchronized (lock) { check(); open = false; } }

    boolean cancel() {
        InputStream reading;
        synchronized (lock) {
            if (!open) return false;
            cancelled = true;
            if (process != null) process.destroyForcibly();
            reading = input;
        }
        if (reading != null) new Thread(() -> {
            try { reading.close(); } catch (IOException ignored) { }
        }, "cancel-input").start();
        return true;
    }

    InputStream track(InputStream stream) throws IOException {
        if (stream == null) throw new IOException("Cannot open the file");
        InputStream tracked = new FilterInputStream(stream) {
            @Override public void close() throws IOException {
                try { super.close(); }
                finally { synchronized (lock) { if (input == this) input = null; } }
            }
        };
        synchronized (lock) { if (!cancelled) { input = tracked; return tracked; } }
        tracked.close();
        throw new CancellationException("Cancelled");
    }

    Process start(String command, boolean root, boolean cancellable) throws IOException {
        synchronized (lock) {
            if (cancellable) check();
            log.accept((root ? "# " : "$ ") + command);
            Process started = Runtime.getRuntime().exec(new String[]{root ? "su" : "sh", "-c", command});
            if (cancellable) process = started;
            return started;
        }
    }

    Result run(String command, long timeout) throws IOException, InterruptedException {
        return await(start(command, true, true), command, timeout, true);
    }
    Result user(String command, long timeout) throws IOException, InterruptedException {
        return await(start(command, false, true), command, timeout, true);
    }
    Result always(String command, long timeout) throws IOException, InterruptedException {
        return await(start(command, true, false), command, timeout, false);
    }

    Result await(Process running, String command, long timeout, boolean cancellable) throws IOException, InterruptedException {
        ProcessOutput out = new ProcessOutput(running.getInputStream(), output);
        ProcessOutput err = new ProcessOutput(running.getErrorStream(), output);
        Thread stdout = new Thread(out, "command-output"), stderr = new Thread(err, "command-error");
        stdout.start(); stderr.start();
        try {
            running.getOutputStream().close();
            if (!running.waitFor(timeout, TimeUnit.MILLISECONDS)) throw new IOException(command + ": timeout");
            stdout.join(); stderr.join();
            if (cancellable) check();
            return new Result(running.exitValue(), out.text(), err.text(), false);
        } finally { finish(running); }
    }

    byte[] read(String command, int limit) throws IOException, InterruptedException {
        Process running = start(command, true, false);
        ProcessOutput err = new ProcessOutput(running.getErrorStream(), output);
        Thread stderr = new Thread(err, "read-error");
        stderr.start();
        try {
            running.getOutputStream().close();
            ByteArrayOutputStream bytes = new ByteArrayOutputStream();
            byte[] buffer = new byte[65536];
            int n;
            InputStream in = running.getInputStream();
            while ((n = in.read(buffer)) != -1) {
                if (bytes.size() + n > limit) throw new IOException("Too much output: " + command);
                bytes.write(buffer, 0, n);
            }
            if (!running.waitFor(30, TimeUnit.SECONDS)) throw new IOException(command + ": timeout");
            stderr.join();
            if (running.exitValue() != 0) throw new IOException(InstallPolicy.failureSummary(err.text()));
            return bytes.toByteArray();
        } finally { finish(running); }
    }

    void write(String command, byte[] bytes) throws IOException, InterruptedException {
        Process running = start(command, true, false);
        ProcessOutput out = new ProcessOutput(running.getInputStream(), output);
        ProcessOutput err = new ProcessOutput(running.getErrorStream(), output);
        Thread stdout = new Thread(out, "write-output"), stderr = new Thread(err, "write-error");
        stdout.start(); stderr.start();
        try {
            try (OutputStream to = running.getOutputStream()) { to.write(bytes); }
            if (!running.waitFor(120, TimeUnit.SECONDS)) throw new IOException(command + ": timeout");
            stdout.join(); stderr.join();
            if (running.exitValue() != 0) throw new IOException(InstallPolicy.failureSummary(out.text() + "\n" + err.text()));
        } finally { finish(running); }
    }

    interface Source { InputStream open() throws IOException; }

    /** Streams a system image into a command. A failure of the file itself is told apart from one of the command. */
    Result pipe(Source from, long size, String command, String changed, Runnable started, Progress progress)
            throws IOException, InterruptedException {
        check();
        Process running = start(command, true, true);
        ProcessOutput out = new ProcessOutput(running.getInputStream(), output);
        ProcessOutput err = new ProcessOutput(running.getErrorStream(), output);
        Thread stdout = new Thread(out, "pipe-output"), stderr = new Thread(err, "pipe-error");
        stdout.start(); stderr.start();
        final boolean[] late = {false};
        Thread watchdog = new Thread(() -> {
            try {
                if (!running.waitFor(2, TimeUnit.HOURS)) {
                    synchronized (late) { late[0] = true; }
                    running.destroyForcibly();
                }
            } catch (InterruptedException ignored) { Thread.currentThread().interrupt(); }
        }, "pipe-timeout");
        watchdog.start();
        IOException failure = null;
        boolean source = false;
        try {
            try {
                InputStream stream;
                try { stream = from.open(); }
                catch (IOException e) { source = true; throw e; }
                try (InputStream in = stream; OutputStream to = running.getOutputStream()) {
                    byte[] buffer = new byte[256 * 1024];
                    long written = 0, last = 0, begun = 0;
                    while (true) {
                        check();
                        int n;
                        try { n = in.read(buffer); }
                        catch (IOException e) { source = true; throw e; }
                        if (n == -1) break;
                        if (n > size - written) { source = true; throw new IOException(changed); }
                        to.write(buffer, 0, n);
                        if (begun == 0) {
                            begun = android.os.SystemClock.elapsedRealtime();
                            started.run();
                        }
                        written += n;
                        long now = android.os.SystemClock.elapsedRealtime();
                        if (now - last > 150 || written == size) {
                            progress.at(written, size, begun);
                            last = now;
                        }
                    }
                    if (written != size) { source = true; throw new IOException(changed); }
                }
            } catch (IOException e) {
                failure = e;
                if (source) running.destroyForcibly();
            } finally {
                try { running.getOutputStream().close(); } catch (IOException ignored) { }
            }
            int code = running.waitFor();
            stdout.join(); stderr.join();
            check();
            synchronized (late) { if (late[0]) throw new IOException("Timed out after two hours"); }
            String note = failure == null ? "" : (source ? "Reading the image: " : "The command ended early: ") + failure.getMessage();
            return new Result(failure != null && code == 0 ? -1 : code, out.text(), err.text() + "\n" + note, source);
        } finally {
            watchdog.interrupt();
            finish(running);
        }
    }

    private void finish(Process running) throws IOException {
        running.destroyForcibly();
        running.getInputStream().close();
        running.getErrorStream().close();
        synchronized (lock) { if (process == running) process = null; }
    }

    static final class Result {
        final int code;
        final String output, error;
        final boolean source;
        Result(int code, String output, String error, boolean source) {
            this.code = code; this.output = output; this.error = error; this.source = source;
        }
        String all() { return output + "\n" + error; }
        String require() throws IOException {
            if (code != 0) throw new IOException(InstallPolicy.failureSummary(all()));
            return output;
        }
    }
}
