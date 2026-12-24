package org.hakios.installer;

import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;
import java.util.zip.CRC32;
import java.util.zip.Deflater;
import java.util.zip.GZIPOutputStream;
import java.util.zip.Inflater;

/** Rewrites the arguments inside hakios.img, as mk-hakios-img.py packs it on a PC. */
final class BootImage {
    static final int MAX_SIZE = 64 << 20;
    private static final int XNUP = 0x50554E58;
    private static final int HEADER = 1632;
    private static final int UNPACKED_MAX = 128 << 20;

    static String identity(byte[] lpMetadata) {
        DsuUpdate.parseLpMetadata(lpMetadata);
        int header = DsuUpdate.rd32(lpMetadata, DsuUpdate.LP_HEADER_OFFSET + 8);
        int tables = DsuUpdate.rd32(lpMetadata, DsuUpdate.LP_HEADER_OFFSET + 44);
        StringBuilder hex = new StringBuilder();
        for (byte b : DsuUpdate.sha256(lpMetadata, 0, DsuUpdate.LP_HEADER_OFFSET + header + tables))
            hex.append(String.format(java.util.Locale.ROOT, "%02x", b & 0xff));
        return hex.toString();
    }

    static String arguments(String current, String identity, boolean firstStart, long epoch) {
        if (!identity.matches("[0-9a-f]{64}")) throw new IllegalArgumentException("invalid DSU identity");
        StringBuilder result = new StringBuilder();
        for (String argument : current.trim().split("\\s+")) {
            if (argument.startsWith("dsudata=") || argument.startsWith("dsudata_id=")
                    || argument.startsWith("hfs_wipe_damaged=")) continue;
            if (argument.startsWith("epoch=")) argument = "epoch=" + epoch;
            result.append(argument).append(' ');
        }
        result.append("dsudata=1 dsudata_id=").append(identity);
        if (firstStart) result.append(" hfs_wipe_damaged=1");
        return result.toString();
    }

    static String readArguments(byte[] image) throws IOException { return new Parts(image).commandLine(); }

    static byte[] forInstallation(byte[] image, String identity, boolean firstStart, long epoch) throws IOException {
        Parts parts = new Parts(image);
        return parts.pack(arguments(parts.commandLine(), identity, firstStart, epoch));
    }

    private static final class Parts {
        final byte[] image, blob, tail;
        final int page, kernelSize;
        int payload, commandAt, commandSize;

        Parts(byte[] image) throws IOException {
            this.image = image;
            if (image.length < HEADER || image.length > MAX_SIZE || !AbSlotBoot.hasAndroidBootMagic(image))
                throw new IOException("not an Android boot image");
            ByteBuffer header = ByteBuffer.wrap(image).order(ByteOrder.LITTLE_ENDIAN);
            kernelSize = header.getInt(8);
            page = header.getInt(36);
            int version = header.getInt(40);
            if (page < 2048 || page > 16384 || Integer.bitCount(page) != 1 || version < 0 || version > 1
                    || header.getInt(24) != 0 || kernelSize <= 18 || kernelSize > image.length - page)
                throw new IOException("unexpected boot image header");
            if ((image[page] & 0xff) != 0x1f || (image[page + 1] & 0xff) != 0x8b || image[page + 2] != 8 || image[page + 3] != 0)
                throw new IOException("the boot image is not a HakiOS image");
            Inflater inflater = new Inflater(true);
            ByteArrayOutputStream unpacked = new ByteArrayOutputStream(48 << 20);
            int used;
            try {
                inflater.setInput(image, page + 10, kernelSize - 10);
                byte[] buffer = new byte[256 * 1024];
                while (!inflater.finished()) {
                    int n = inflater.inflate(buffer);
                    if (n == 0 && (inflater.needsInput() || inflater.needsDictionary())) throw new IOException("truncated boot image");
                    if (unpacked.size() + n > UNPACKED_MAX) throw new IOException("boot image is too large");
                    unpacked.write(buffer, 0, n);
                }
                used = 10 + (int) inflater.getBytesRead() + 8;
            } catch (java.util.zip.DataFormatException e) { throw new IOException("damaged boot image", e); }
            finally { inflater.end(); }
            blob = unpacked.toByteArray();
            CRC32 crc = new CRC32();
            crc.update(blob);
            if (used > kernelSize || header.getInt(page + used - 8) != (int) crc.getValue()
                    || header.getInt(page + used - 4) != blob.length) throw new IOException("damaged boot image");
            tail = Arrays.copyOfRange(image, page + used, page + kernelSize);
            findCommandLine();
        }

        private void findCommandLine() throws IOException {
            ByteBuffer data = ByteBuffer.wrap(blob).order(ByteOrder.LITTLE_ENDIAN);
            if (blob.length < 64) throw new IOException("the boot image is not a HakiOS image");
            long firmware = data.getLong(16);
            if (firmware <= 0 || firmware > blob.length) throw new IOException("the boot image is not a HakiOS image");
            for (int at = (int) firmware; at <= blob.length - 32; at += 16) {
                if (data.getInt(at) != XNUP) continue;
                long end = at + 8L + (data.getInt(at + 4) & 0xffffffffL);
                if (end > blob.length) continue;
                int entry = at + 8;
                while (entry + 24 <= end && blob[entry] != 0) {
                    int nameEnd = entry;
                    while (nameEnd < entry + 16 && blob[nameEnd] != 0) nameEnd++;
                    long size = data.getInt(entry + 16) & 0xffffffffL;
                    long next = entry + 24 + ((size + 15) & ~15L);
                    if (next > end) break;
                    if (new String(blob, entry, nameEnd - entry, StandardCharsets.US_ASCII).equals("cmdline")) {
                        payload = at;
                        commandAt = entry;
                        commandSize = (int) size;
                        return;
                    }
                    entry = (int) next;
                }
            }
            throw new IOException("the boot image has no HakiOS arguments");
        }

        String commandLine() {
            int end = commandAt + 24, limit = end + commandSize;
            while (end < limit && blob[end] != 0) end++;
            return new String(blob, commandAt + 24, end - commandAt - 24, StandardCharsets.US_ASCII);
        }

        byte[] pack(String arguments) throws IOException {
            byte[] text = (arguments + "\0").getBytes(StandardCharsets.US_ASCII);
            int oldEnd = commandAt + 24 + ((commandSize + 15) & ~15);
            int payloadEnd = payload + 8 + DsuUpdate.rd32(blob, payload + 4);
            int body = commandAt + 24 + ((text.length + 15) & ~15) + payloadEnd - oldEnd;
            ByteBuffer data = ByteBuffer.allocate((body + 15) & ~15).order(ByteOrder.LITTLE_ENDIAN);
            data.put(blob, 0, commandAt + 16).putInt(text.length).putInt(0).put(text);
            data.position(commandAt + 24 + ((text.length + 15) & ~15));
            data.put(blob, oldEnd, payloadEnd - oldEnd);
            data.putInt(payload + 4, body - payload - 8);

            ByteArrayOutputStream kernelOut = new ByteArrayOutputStream(kernelSize + 65536);
            try (GZIPOutputStream gzip = new GZIPOutputStream(kernelOut, 65536) {{ def.setLevel(Deflater.DEFAULT_COMPRESSION); }}) {
                gzip.write(data.array());
            }
            kernelOut.write(tail);
            byte[] kernel = kernelOut.toByteArray();
            int ramdiskSize = DsuUpdate.rd32(image, 16);
            int ramdiskAt = page + pages(kernelSize);
            if (ramdiskSize < 0 || ramdiskAt + (long) ramdiskSize > image.length) throw new IOException("truncated boot image");
            byte[] result = new byte[page + pages(kernel.length) + pages(ramdiskSize)];
            System.arraycopy(image, 0, result, 0, page);
            System.arraycopy(kernel, 0, result, page, kernel.length);
            System.arraycopy(image, ramdiskAt, result, page + pages(kernel.length), ramdiskSize);
            ByteBuffer header = ByteBuffer.wrap(result).order(ByteOrder.LITTLE_ENDIAN);
            header.putInt(8, kernel.length);
            byte[] digest = digest(kernel, Arrays.copyOfRange(image, ramdiskAt, ramdiskAt + ramdiskSize), header.getInt(40));
            Arrays.fill(result, 576, 608, (byte) 0);
            System.arraycopy(digest, 0, result, 576, digest.length);
            if (result.length > MAX_SIZE) throw new IOException("boot image is too large");
            return result;
        }

        private int pages(int size) { return (size + page - 1) / page * page; }
    }

    private static byte[] digest(byte[] kernel, byte[] ramdisk, int version) {
        try {
            MessageDigest sha = MessageDigest.getInstance("SHA-1");
            for (byte[] part : new byte[][]{kernel, ramdisk, {}}) {
                sha.update(part);
                sha.update(ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putInt(part.length).array());
            }
            if (version >= 1) sha.update(new byte[4]);
            return sha.digest();
        } catch (NoSuchAlgorithmException e) { throw new IllegalStateException(e); }
    }

    static byte[] readAll(java.io.InputStream stream) throws IOException {
        ByteArrayOutputStream bytes = new ByteArrayOutputStream(16 << 20);
        byte[] buffer = new byte[65536];
        int n;
        while ((n = stream.read(buffer)) != -1) {
            if (bytes.size() + n > MAX_SIZE) throw new IOException("boot image is too large");
            bytes.write(buffer, 0, n);
        }
        return bytes.toByteArray();
    }
}
