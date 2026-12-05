package org.hakios.installer;

import java.nio.charset.StandardCharsets;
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
                + "\"" + helperPath + "\" \"/dev/$sg\" " + bootLun + "; "
                + "cur=$(cat /sys/devices/platform/soc/1d84000.ufshc/attributes/boot_lun_enabled 2>/dev/null || true); "
                + "case \"$cur\" in *0" + bootLun + "|" + bootLun + ") ;; "
                + "*) echo \"UFS boot_lun_enabled verification failed: $cur\" >&2; exit 1 ;; esac";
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
                rd32(bakHdr, 80) != entCount || rd32(bakHdr, 84) != entSize || rd32(bakHdr, 88) != priEntCrc) {
            throw new IllegalArgumentException("primary/backup GPT metadata mismatch");
        }

        int tableBytes = entCount * entSize;
        if (priEntries.length < tableBytes || bakEntries.length < tableBytes) {
            throw new IllegalArgumentException("GPT entry buffer too small");
        }
        if (crc32(priEntries, 0, tableBytes) != priEntCrc || crc32(bakEntries, 0, tableBytes) != priEntCrc) {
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

        long newAct = packAttributes(oldAct, 2, 0, 7, 1, 0);
        long newTgt = packAttributes(oldTgt, 3, 1, 1, 0, 0);
        wr64(priEntries, actOff, newAct);
        wr64(priEntries, tgtOff, newTgt);
        System.arraycopy(priEntries, 0, bakEntries, 0, tableBytes);

        int newEntCrc = crc32(priEntries, 0, tableBytes);
        sealHeader(priHdr, priHdrSize, newEntCrc);
        sealHeader(bakHdr, bakHdrSize, newEntCrc);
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
