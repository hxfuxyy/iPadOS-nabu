package org.hakios.installer;

import java.nio.charset.StandardCharsets;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.ArrayList;
import java.util.Collections;
import java.util.HashMap;
import java.util.List;
import java.util.Map;

final class DsuUpdate {
    static final int LP_GEOMETRY_MAGIC = 0x616c4467;
    static final int LP_GEOMETRY_SIZE = 52;
    static final int LP_HEADER_OFFSET = 4096;
    static final int LP_HEADER_MAGIC = 0x414c5030;
    static final int LP_PARTITION_DESC_SIZE = 52;
    static final int LP_EXTENT_DESC_SIZE = 24;
    static final int LP_BLOCK_DEVICE_DESC_SIZE = 64;
    static final int BLOCK_SIZE = 4096;
    static final String USERDATA_DEVICE = "/dev/block/by-name/userdata";

    static final class Extent {
        final long sector;
        final long sectors;

        Extent(long sector, long sectors) {
            this.sector = sector;
            this.sectors = sectors;
        }
    }

    static final class WriteOp {
        final long skipBlocks;
        final long seekBlocks;
        final long countBlocks;

        WriteOp(long skipBlocks, long seekBlocks, long countBlocks) {
            this.skipBlocks = skipBlocks;
            this.seekBlocks = seekBlocks;
            this.countBlocks = countBlocks;
        }
    }

    static final class Metadata {
        final long devSize;
        final long systemSize;
        final long userdataSize;
        final List<Extent> systemExtents;
        final List<Extent> userdataExtents;

        Metadata(long devSize, long systemSize, long userdataSize,
                List<Extent> systemExtents, List<Extent> userdataExtents) {
            this.devSize = devSize;
            this.systemSize = systemSize;
            this.userdataSize = userdataSize;
            this.systemExtents = Collections.unmodifiableList(systemExtents);
            this.userdataExtents = Collections.unmodifiableList(userdataExtents);
        }
    }

    static final class Plan {
        final long devSize;
        final long existingSystemSize;
        final long userdataSize;
        final long imageSize;
        final List<WriteOp> writes;

        Plan(long devSize, long existingSystemSize, long userdataSize, long imageSize, List<WriteOp> writes) {
            this.devSize = devSize;
            this.existingSystemSize = existingSystemSize;
            this.userdataSize = userdataSize;
            this.imageSize = imageSize;
            this.writes = Collections.unmodifiableList(writes);
        }
    }

    static String resolveActiveSlot(String activeContent, String lpMetadataListing) {
        String slot = activeContent == null ? "" : activeContent.replaceAll("[\\r\\n\\s]+", "");
        if (slot.isEmpty() && lpMetadataListing != null) {
            List<String> found = new ArrayList<>();
            for (String rawLine : lpMetadataListing.split("[\\r\\n]+")) {
                String line = rawLine.trim();
                if (line.startsWith("/metadata/gsi/dsu/") && line.endsWith("/lp_metadata")) {
                    String middle = line.substring("/metadata/gsi/dsu/".length(),
                            line.length() - "/lp_metadata".length());
                    if (!middle.isEmpty() && middle.indexOf('/') < 0) {
                        found.add(middle);
                    }
                }
            }
            if (found.size() == 1) {
                slot = found.get(0);
            }
        }
        if (slot.isEmpty() || !slot.matches("^[A-Za-z0-9._-]+$")) {
            throw new IllegalArgumentException("could not determine active DSU slot under /metadata/gsi/dsu");
        }
        return slot;
    }

    static String lpMetadataPath(String slot) {
        if (slot == null || !slot.matches("^[A-Za-z0-9._-]+$")) {
            throw new IllegalArgumentException("invalid active DSU slot name: " + slot);
        }
        return "/metadata/gsi/dsu/" + slot + "/lp_metadata";
    }

    static Metadata parseLpMetadata(byte[] raw) {
        if (raw == null || raw.length < LP_HEADER_OFFSET + 128
                || rd32(raw, 0) != LP_GEOMETRY_MAGIC || rd32(raw, 4) != LP_GEOMETRY_SIZE) {
            throw new IllegalArgumentException("invalid LP geometry");
        }
        verifyHash(raw, 0, LP_GEOMETRY_SIZE, 8);

        int hOff = LP_HEADER_OFFSET;
        int hs = rd32(raw, hOff + 8);
        int ts = rd32(raw, hOff + 44);
        if (rd32(raw, hOff) != LP_HEADER_MAGIC || (hs != 128 && hs != 256)
                || ts < 0 || (long) hOff + hs + ts > raw.length) {
            throw new IllegalArgumentException("invalid LP header or table bounds");
        }
        verifyHash(raw, hOff, hs, 12);

        int tOff = hOff + hs;
        byte[] tableHash = sha256(raw, tOff, ts);
        for (int i = 0; i < 32; i++) {
            if (tableHash[i] != raw[hOff + 48 + i]) {
                throw new IllegalArgumentException("LP tables checksum mismatch");
            }
        }

        long po = u32(raw, hOff + 80);
        long pn = u32(raw, hOff + 84);
        long ps = u32(raw, hOff + 88);
        long eo = u32(raw, hOff + 92);
        long en = u32(raw, hOff + 96);
        long es = u32(raw, hOff + 100);
        long doff = u32(raw, hOff + 116);
        long dn = u32(raw, hOff + 120);
        long ds = u32(raw, hOff + 124);

        if (ps != LP_PARTITION_DESC_SIZE || es != LP_EXTENT_DESC_SIZE || ds != LP_BLOCK_DEVICE_DESC_SIZE) {
            throw new IllegalArgumentException("unexpected LP descriptor stride");
        }
        if (dn != 1 || pn > 4096 || en > 65536
                || po + pn * ps > ts || eo + en * es > ts || doff + dn * ds > ts) {
            throw new IllegalArgumentException("invalid LP table bounds or block device count");
        }

        int devOff = tOff + (int) doff;
        long firstSector = rd64(raw, devOff);
        long devSize = rd64(raw, devOff + 16);
        String devName = asciiZ(raw, devOff + 24, 36);
        if (!"userdata".equals(devName) || firstSector < 0 || firstSector % 8L != 0
                || devSize <= 0 || devSize % BLOCK_SIZE != 0) {
            throw new IllegalArgumentException("unexpected LP block device");
        }
        long devSectors = devSize / 512L;

        List<Extent> allExtents = new ArrayList<>((int) en);
        for (int j = 0; j < (int) en; j++) {
            int eOff = tOff + (int) eo + j * LP_EXTENT_DESC_SIZE;
            long n = rd64(raw, eOff);
            int kind = rd32(raw, eOff + 8);
            long sector = rd64(raw, eOff + 12);
            int source = rd32(raw, eOff + 20);
            if (n <= 0 || n % 8L != 0 || sector < 0 || sector % 8L != 0 || kind != 0 || source != 0) {
                throw new IllegalArgumentException("extent " + j + " is not 4096-byte aligned linear userdata");
            }
            if (sector < firstSector || n > devSectors || sector > devSectors - n) {
                throw new IllegalArgumentException("extent " + j + " out of userdata bounds");
            }
            for (int k = 0; k < allExtents.size(); k++) {
                Extent prev = allExtents.get(k);
                if (sector < prev.sector + prev.sectors && prev.sector < sector + n) {
                    throw new IllegalArgumentException("overlapping extents " + k + " and " + j);
                }
            }
            allExtents.add(new Extent(sector, n));
        }

        Map<String, List<Extent>> parts = new HashMap<>();
        for (int i = 0; i < (int) pn; i++) {
            int pOff = tOff + (int) po + i * LP_PARTITION_DESC_SIZE;
            String name = asciiZ(raw, pOff, 36);
            long first = u32(raw, pOff + 40);
            long count = u32(raw, pOff + 44);
            if (name.isEmpty() || count == 0 || first + count > en || parts.containsKey(name)) {
                throw new IllegalArgumentException("invalid partition " + name);
            }
            List<Extent> list = new ArrayList<>((int) count);
            for (int j = (int) first; j < (int) (first + count); j++) {
                list.add(allExtents.get(j));
            }
            parts.put(name, list);
        }

        List<Extent> sysExtents = parts.get("system_gsi");
        if (sysExtents == null) {
            throw new IllegalArgumentException("system_gsi not found in lp_metadata");
        }
        List<Extent> dataExtents = parts.get("userdata_gsi");
        if (dataExtents == null) {
            throw new IllegalArgumentException("userdata_gsi not found in lp_metadata");
        }

        for (Extent s : sysExtents) {
            for (Extent d : dataExtents) {
                if (s.sector < d.sector + d.sectors && d.sector < s.sector + s.sectors) {
                    throw new IllegalArgumentException("system_gsi overlaps userdata_gsi");
                }
            }
        }

        long systemSize = sumBytes(sysExtents);
        long userdataSize = sumBytes(dataExtents);
        return new Metadata(devSize, systemSize, userdataSize, sysExtents, dataExtents);
    }

    static Plan buildPlan(Metadata meta, long newImageSize) {
        if (meta == null) throw new IllegalArgumentException("missing LP metadata");
        if (newImageSize <= 0 || newImageSize % BLOCK_SIZE != 0) {
            throw new IllegalArgumentException("image size must be a positive multiple of 4096 bytes");
        }
        if (newImageSize > meta.systemSize) {
            throw new IllegalArgumentException("new image (" + newImageSize + " bytes) exceeds existing system_gsi ("
                    + meta.systemSize + " bytes)");
        }
        long remBlocks = newImageSize / BLOCK_SIZE;
        long srcBlock = 0;
        List<WriteOp> writes = new ArrayList<>();
        for (Extent ext : meta.systemExtents) {
            if (remBlocks == 0) break;
            long extBlocks = ext.sectors / 8L;
            long take = Math.min(remBlocks, extBlocks);
            writes.add(new WriteOp(srcBlock, ext.sector / 8L, take));
            srcBlock += take;
            remBlocks -= take;
        }
        if (remBlocks != 0) {
            throw new IllegalStateException("internal extent accounting error");
        }
        return new Plan(meta.devSize, meta.systemSize, meta.userdataSize, newImageSize, writes);
    }

    static void verifyDeviceSize(long actualDevSize, long expectedDevSize) {
        if (actualDevSize <= 0 || actualDevSize != expectedDevSize) {
            throw new IllegalArgumentException("userdata size mismatch (device " + actualDevSize
                    + " vs lp_metadata " + expectedDevSize + ")");
        }
    }

    static String writeExtentCommand(String imagePath, WriteOp op) {
        if (imagePath == null || !imagePath.matches("/[A-Za-z0-9/_.~=+\\-]+")) {
            throw new IllegalArgumentException("invalid image path: " + imagePath);
        }
        if (op == null || op.skipBlocks < 0 || op.seekBlocks < 0 || op.countBlocks <= 0) {
            throw new IllegalArgumentException("invalid extent write operation");
        }
        return "dd if=\"" + imagePath + "\" of=\"" + USERDATA_DEVICE + "\" bs=" + BLOCK_SIZE
                + " skip=" + op.skipBlocks + " seek=" + op.seekBlocks + " count=" + op.countBlocks
                + " conv=notrunc,fsync";
    }

    private static long sumBytes(List<Extent> extents) {
        long total = 0;
        for (Extent ext : extents) {
            if (ext.sectors > Long.MAX_VALUE / 512L) {
                throw new IllegalArgumentException("extent size overflow");
            }
            long bytes = ext.sectors * 512L;
            if (total > Long.MAX_VALUE - bytes) {
                throw new IllegalArgumentException("partition size overflow");
            }
            total += bytes;
        }
        return total;
    }

    private static void verifyHash(byte[] raw, int off, int len, int hashRelOff) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            md.update(raw, off, hashRelOff);
            md.update(new byte[32]);
            md.update(raw, off + hashRelOff + 32, len - hashRelOff - 32);
            byte[] actual = md.digest();
            for (int i = 0; i < 32; i++) {
                if (actual[i] != raw[off + hashRelOff + i]) {
                    throw new IllegalArgumentException("LP checksum mismatch");
                }
            }
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException("SHA-256 unavailable", e);
        }
    }

    static byte[] sha256(byte[] raw, int off, int len) {
        try {
            MessageDigest md = MessageDigest.getInstance("SHA-256");
            md.update(raw, off, len);
            return md.digest();
        } catch (NoSuchAlgorithmException e) {
            throw new IllegalStateException("SHA-256 unavailable", e);
        }
    }

    private static String asciiZ(byte[] raw, int off, int maxLen) {
        int len = 0;
        while (len < maxLen && raw[off + len] != 0) {
            if ((raw[off + len] & 0x80) != 0) {
                throw new IllegalArgumentException("non-ASCII metadata string");
            }
            len++;
        }
        return new String(raw, off, len, StandardCharsets.US_ASCII);
    }

    static int rd32(byte[] b, int o) {
        return (b[o] & 0xFF) | ((b[o + 1] & 0xFF) << 8)
                | ((b[o + 2] & 0xFF) << 16) | ((b[o + 3] & 0xFF) << 24);
    }

    static long u32(byte[] b, int o) {
        return rd32(b, o) & 0xFFFFFFFFL;
    }

    static long rd64(byte[] b, int o) {
        return (rd32(b, o) & 0xFFFFFFFFL) | ((rd32(b, o + 4) & 0xFFFFFFFFL) << 32);
    }
}
