package org.hakios.installer;

import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.List;
import java.util.zip.CRC32;

final class AbSlotBoot {
    static final long GPT_SIGNATURE = 0x5452415020494645L;
    static final long ATTR_ALL_MASK = 0xFFL << 48;
    private static final byte[] ANDROID_MAGIC = "ANDROID!".getBytes(StandardCharsets.US_ASCII);

    static String inactiveSuffix(String activeSuffix) {
        if ("_a".equals(activeSuffix)) return "_b";
        if ("_b".equals(activeSuffix)) return "_a";
        throw new IllegalArgumentException("invalid active slot suffix: " + activeSuffix);
    }

    static int bootLunForSuffix(String suffix) {
        if ("_a".equals(suffix)) return 1;
        if ("_b".equals(suffix)) return 2;
        throw new IllegalArgumentException("invalid slot suffix: " + suffix);
    }

    static String readBootLunCommand(String helperPath, String xblDev) {
        String command = setBootLunCommand(helperPath, xblDev, 1);
        return command.substring(0, command.lastIndexOf(" 1 ||"));
    }

    static String setBootLunCommand(String helperPath, String xblDev, int bootLun) {
        if (helperPath == null || !helperPath.matches("/[A-Za-z0-9/_.~=+\\-]+")) {
            throw new IllegalArgumentException("invalid bootlun helper path: " + helperPath);
        }
        if (bootLun != 1 && bootLun != 2) {
            throw new IllegalArgumentException("invalid UFS boot LUN: " + bootLun);
        }
        String lunDev = resolveLun(xblDev);
        String blkName = lunDev.substring(lunDev.lastIndexOf('/') + 1);
        return "sg=$(ls /sys/block/" + blkName + "/device/scsi_generic 2>/dev/null | head -n 1); "
                + "[ -n \"$sg\" ] && [ -c \"/dev/$sg\" ] || { echo 'UFS sg node not found for " + blkName + "' >&2; exit 1; }; "
                + "\"" + helperPath + "\" \"/dev/$sg\" " + bootLun + " || { echo \"UFS boot LUN was not switched: $?\" >&2; exit 1; }";
    }

    static boolean hasAndroidBootMagic(byte[] header) {
        if (header == null || header.length < ANDROID_MAGIC.length) return false;
        for (int i = 0; i < ANDROID_MAGIC.length; i++) {
            if (header[i] != ANDROID_MAGIC[i]) return false;
        }
        return true;
    }

    static String flashCommand(String imagePath, String targetDev, String activeDev) {
        if (imagePath == null || imagePath.isEmpty()) throw new IllegalArgumentException("empty image path");
        if (targetDev == null || targetDev.isEmpty() || activeDev == null || activeDev.isEmpty()) {
            throw new IllegalArgumentException("empty block device path");
        }
        if (targetDev.equals(activeDev)) {
            throw new IllegalArgumentException("refusing to flash active slot device: " + targetDev);
        }
        return "dd if=\"" + imagePath + "\" of=\"" + targetDev + "\" bs=4096 conv=fsync";
    }

    static String resolveLun(String devPath) {
        if (devPath == null || !devPath.matches("/dev/[A-Za-z0-9/_.-]+")) {
            throw new IllegalArgumentException("invalid block device path: " + devPath);
        }
        int end = devPath.length();
        while (end > 0 && devPath.charAt(end - 1) >= '0' && devPath.charAt(end - 1) <= '9') {
            end--;
        }
        if (end == devPath.length() || end <= 5) {
            throw new IllegalArgumentException("cannot resolve LUN from device path: " + devPath);
        }
        return devPath.substring(0, end);
    }

    static int detectBlockSize(byte[] lba1At512, byte[] lba1At4096) {
        if (lba1At4096 != null && lba1At4096.length >= 4096 && rd64(lba1At4096, 0) == GPT_SIGNATURE) {
            return 4096;
        }
        if (lba1At512 != null && lba1At512.length >= 512 && rd64(lba1At512, 0) == GPT_SIGNATURE) {
            return 512;
        }
        throw new IllegalArgumentException("no GPT header found");
    }

    static String readBlockCommand(String lunPath, int blockSize, long lba, long count) {
        if (lunPath == null || !lunPath.matches("/dev/[A-Za-z0-9/_.-]+")) {
            throw new IllegalArgumentException("invalid LUN path: " + lunPath);
        }
        if ((blockSize != 512 && blockSize != 4096) || lba < 1L || count < 1L) {
            throw new IllegalArgumentException("invalid GPT read geometry");
        }
        return "dd if=\"" + lunPath + "\" bs=" + blockSize + " skip=" + lba + " count=" + count + " 2>/dev/null";
    }

    static String writeBlockCommand(String filePath, String lunPath, int blockSize, long lba, long count) {
        if (filePath == null || filePath.isEmpty() || lunPath == null || !lunPath.matches("/dev/[A-Za-z0-9/_.-]+")) {
            throw new IllegalArgumentException("invalid GPT write paths");
        }
        if ((blockSize != 512 && blockSize != 4096) || lba < 1L || count < 1L) {
            throw new IllegalArgumentException("invalid GPT write geometry");
        }
        return "dd if=\"" + filePath + "\" of=\"" + lunPath + "\" bs=" + blockSize
                + " seek=" + lba + " count=" + count + " conv=notrunc,fsync";
    }

    static long packAttributes(long base, int priority, int active, int tries, int successful, int unbootable) {
        long v = base & ~ATTR_ALL_MASK;
        v |= ((long) (priority & 0x3)) << 48;
        v |= ((long) (active & 0x1)) << 50;
        v |= ((long) (tries & 0x7)) << 51;
        v |= ((long) (successful & 0x1)) << 54;
        v |= ((long) (unbootable & 0x1)) << 55;
        return v;
    }

    static int crc32(byte[] buf, int off, int len) {
        CRC32 c = new CRC32();
        c.update(buf, off, len);
        return (int) c.getValue();
    }

    static void prepareOneShotGpt(byte[] priHdr, byte[] priEntries, byte[] bakHdr, byte[] bakEntries,
            int blockSize, long lastBlock, String activeSuffix) {
        String targetSuffix = inactiveSuffix(activeSuffix);
        String activeName = "boot" + activeSuffix;
        String targetName = "boot" + targetSuffix;

        int priHdrSize = validateHeader(priHdr, blockSize, 1L);
        long altLba = rd64(priHdr, 32);
        if (altLba <= 1L || altLba > lastBlock) {
            throw new IllegalArgumentException("invalid backup LBA");
        }
        int bakHdrSize = validateHeader(bakHdr, blockSize, altLba);
        if (rd64(bakHdr, 32) != 1L) {
            throw new IllegalArgumentException("backup alternate LBA mismatch");
        }

        int entCount = rd32(priHdr, 80);
        int entSize = rd32(priHdr, 84);
        int priEntCrc = rd32(priHdr, 88);
        if (entCount <= 0 || entSize < 128 ||
                rd32(bakHdr, 80) != entCount || rd32(bakHdr, 84) != entSize) {
            throw new IllegalArgumentException("primary/backup GPT metadata mismatch");
        }

        int tableBytes = entCount * entSize;
        if (priEntries.length < tableBytes || bakEntries.length < tableBytes) {
            throw new IllegalArgumentException("GPT entry buffer too small");
        }
        if (crc32(priEntries, 0, tableBytes) != priEntCrc) {
            throw new IllegalArgumentException("GPT entry CRC32 mismatch");
        }

        int idxActive = findEntry(priEntries, entCount, entSize, activeName);
        int idxTarget = findEntry(priEntries, entCount, entSize, targetName);
        if (idxActive < 0 || idxTarget < 0 || idxActive == idxTarget) {
            throw new IllegalArgumentException("boot_a/boot_b entries not found");
        }

        int actOff = idxActive * entSize + 48;
        int tgtOff = idxTarget * entSize + 48;
        long oldAct = rd64(priEntries, actOff);
        long oldTgt = rd64(priEntries, tgtOff);
        if (((oldAct >>> 54) & 1L) != 1L || ((oldAct >>> 55) & 1L) != 0L) {
            throw new IllegalStateException("active Android slot is not marked successful+bootable");
        }
        if (((oldTgt >>> 50) & 1L) == 1L && (((oldTgt >>> 54) & 1L) == 1L || ((oldTgt >>> 51) & 7L) > 1L)) {
            throw new IllegalStateException("the other slot is already the next one to start: an Android update waits for a restart");
        }

        if (!typesValid(priEntries, entCount, entSize, activeSuffix)) {
            throw new IllegalStateException("the partition types do not belong to the active slot");
        }

        long newAct = packAttributes(oldAct, 2, 0, 7, 1, 0);
        long newTgt = packAttributes(oldTgt, 3, 1, 1, 0, 0);
        wr64(priEntries, actOff, newAct);
        wr64(priEntries, tgtOff, newTgt);
        for (int[] pair : pairs(priEntries, entCount, entSize)) {
            for (int i = 0; i < 16; i++) {
                byte type = priEntries[pair[0] * entSize + i];
                priEntries[pair[0] * entSize + i] = priEntries[pair[1] * entSize + i];
                priEntries[pair[1] * entSize + i] = type;
            }
        }
        if (!typesValid(priEntries, entCount, entSize, targetSuffix)) {
            throw new IllegalStateException("the partition types of the other slot are not usable");
        }
        System.arraycopy(priEntries, 0, bakEntries, 0, tableBytes);

        int newEntCrc = crc32(priEntries, 0, tableBytes);
        sealHeader(priHdr, priHdrSize, newEntCrc);
        sealHeader(bakHdr, bakHdrSize, newEntCrc);
    }

    private static final byte[] UNUSED = {(byte) 0xd4, 0x6c, 0x03, 0x77, (byte) 0xd5, 0x03, (byte) 0xbb, 0x42,
            (byte) 0x8e, (byte) 0xd1, 0x37, (byte) 0xe5, (byte) 0xa8, (byte) 0x8b, (byte) 0xaa, 0x34};

    /** The chip starts the abl that has the abl type. That one refuses a slot whose boot has the same type as its abl. */
    static boolean typesValid(byte[] table, int count, int size, String suffix) {
        int boot = findEntry(table, count, size, "boot" + suffix), abl = findEntry(table, count, size, "abl" + suffix);
        return boot >= 0 && abl >= 0 && !Arrays.equals(Arrays.copyOfRange(table, abl * size, abl * size + 16), UNUSED) && !Arrays.equals(Arrays.copyOfRange(table, boot * size, boot * size + 16),
                Arrays.copyOfRange(table, abl * size, abl * size + 16));
    }

    /** Entry numbers of every name_a and its name_b. */
    static List<int[]> pairs(byte[] table, int count, int size) {
        List<int[]> found = new ArrayList<>();
        for (int i = 0; i < count; i++) {
            String name = entryName(table, i, size);
            if (!name.endsWith("_a")) continue;
            int other = findEntry(table, count, size, name.substring(0, name.length() - 1) + "b");
            if (other >= 0) found.add(new int[]{i, other});
        }
        return found;
    }

    /** What the other slot needs from its own firmware to reach the boot image. Android's own partitions are left out. */
    static List<String> firmware(byte[] table, int count, int size) {
        List<String> skip = Arrays.asList("boot", "dtbo", "vbmeta", "vbmeta_system", "vendor_boot", "recovery", "modem", "dsp", "bluetooth", "logo");
        List<String> names = new ArrayList<>(Arrays.asList("xbl", "xbl_config"));
        for (int[] pair : pairs(table, count, size)) {
            String name = entryName(table, pair[0], size);
            name = name.substring(0, name.length() - 2);
            if (!name.matches("[A-Za-z0-9_]+")) throw new IllegalArgumentException("unexpected partition name");
            if (!skip.contains(name) && !names.contains(name)) names.add(name);
        }
        return names;
    }

    /** Prints the names whose two copies differ. */
    static String compareFirmwareCommand(String directory, List<String> names) {
        if (directory == null || !directory.matches("/dev/[A-Za-z0-9/_.-]+")) throw new IllegalArgumentException("invalid partition directory");
        String a = "\"" + directory + "/${n}_a\"", b = "\"" + directory + "/${n}_b\"";
        return "for n in " + String.join(" ", names) + "; do s=$(blockdev --getsize64 " + a + ") t=$(blockdev --getsize64 " + b
                + ") && cmp -s -n $((s < t ? s : t)) " + a + " " + b + " || echo \"$n\"; done";
    }

    private static String entryName(byte[] table, int index, int size) {
        StringBuilder name = new StringBuilder();
        for (int i = 0; i < 36; i++) {
            int at = index * size + 56 + i * 2;
            int c = (table[at] & 0xFF) | ((table[at + 1] & 0xFF) << 8);
            if (c == 0) break;
            name.append((char) c);
        }
        return name.toString();
    }

    private static int validateHeader(byte[] blk, int blockSize, long expectedLba) {
        if (blk == null || blk.length < blockSize || rd64(blk, 0) != GPT_SIGNATURE) {
            throw new IllegalArgumentException("missing GPT signature");
        }
        int hdrSize = rd32(blk, 12);
        int hdrCrc = rd32(blk, 16);
        long myLba = rd64(blk, 24);
        if (hdrSize < 92 || hdrSize > blockSize || myLba != expectedLba) {
            throw new IllegalArgumentException("invalid GPT header");
        }
        byte[] copy = new byte[hdrSize];
        System.arraycopy(blk, 0, copy, 0, hdrSize);
        wr32(copy, 16, 0);
        if (crc32(copy, 0, hdrSize) != hdrCrc) {
            throw new IllegalArgumentException("invalid GPT header CRC32");
        }
        return hdrSize;
    }

    private static void sealHeader(byte[] blk, int hdrSize, int entriesCrc) {
        wr32(blk, 88, entriesCrc);
        wr32(blk, 16, 0);
        wr32(blk, 16, crc32(blk, 0, hdrSize));
    }

    private static int findEntry(byte[] table, int count, int entrySize, String asciiName) {
        for (int i = 0; i < count; i++) {
            int off = i * entrySize + 56;
            boolean match = true;
            for (int c = 0; c < asciiName.length(); c++) {
                int ch = (table[off + c * 2] & 0xFF) | ((table[off + c * 2 + 1] & 0xFF) << 8);
                if (ch != asciiName.charAt(c)) {
                    match = false;
                    break;
                }
            }
            if (match && asciiName.length() < 36) {
                int term = (table[off + asciiName.length() * 2] & 0xFF) |
                        ((table[off + asciiName.length() * 2 + 1] & 0xFF) << 8);
                if (term != 0) match = false;
            }
            if (match) return i;
        }
        return -1;
    }

    static int rd32(byte[] b, int o) {
        return (b[o] & 0xFF) | ((b[o + 1] & 0xFF) << 8) |
                ((b[o + 2] & 0xFF) << 16) | ((b[o + 3] & 0xFF) << 24);
    }

    static long rd64(byte[] b, int o) {
        return (rd32(b, o) & 0xFFFFFFFFL) | ((rd32(b, o + 4) & 0xFFFFFFFFL) << 32);
    }

    static void wr32(byte[] b, int o, int v) {
        b[o] = (byte) (v & 0xFF);
        b[o + 1] = (byte) ((v >>> 8) & 0xFF);
        b[o + 2] = (byte) ((v >>> 16) & 0xFF);
        b[o + 3] = (byte) ((v >>> 24) & 0xFF);
    }

    static void wr64(byte[] b, int o, long v) {
        wr32(b, o, (int) v);
        wr32(b, o + 4, (int) (v >>> 32));
    }
}
