package org.hakios.installer;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.charset.StandardCharsets;
import java.util.function.Consumer;

/** One reader per process stream. The caller must join its thread before text(). */
final class ProcessOutput implements Runnable {
    private final InputStream input;
    private final Consumer<String> onLine;
    private final ByteArrayOutputStream bytes = new ByteArrayOutputStream();
    private IOException failure;

    ProcessOutput(InputStream input, Consumer<String> onLine) { this.input = input; this.onLine = onLine; }
    @Override public void run() {
        ByteArrayOutputStream line = new ByteArrayOutputStream();
        byte[] buffer = new byte[4096];
        try {
            int n;
            while ((n = input.read(buffer)) != -1) {
                bytes.write(buffer, 0, n);
                for (int i = 0; i < n; i++) {
                    if (buffer[i] == '\n' || buffer[i] == '\r') {
                        if (line.size() != 0) {
                            onLine.accept(new String(line.toByteArray(), StandardCharsets.UTF_8));
                            line.reset();
                        }
                    } else line.write(buffer[i]);
                }
            }
        } catch (IOException e) { failure = e; }
        if (line.size() != 0) onLine.accept(new String(line.toByteArray(), StandardCharsets.UTF_8));
    }
    String text() throws IOException {
        if (failure != null) throw new IOException("Could not collect complete command output", failure);
        return new String(bytes.toByteArray(), StandardCharsets.UTF_8);
    }
}
