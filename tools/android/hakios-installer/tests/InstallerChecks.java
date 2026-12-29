package org.hakios.installer;

import java.util.zip.GZIPOutputStream;
import java.util.zip.GZIPInputStream;
import java.util.Arrays;
import java.nio.ByteOrder;
import java.nio.ByteBuffer;
import java.io.ByteArrayOutputStream;
import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/** Offline checks: no Android runtime, su, gsid, network, or device. */
public final class InstallerChecks {
    private static void check(boolean condition, String reason) {
        if (!condition) throw new AssertionError(reason);
    }
    public static void main(String[] args) throws Exception {
        check(InstallPolicy.spaceRefusal("Could not start live image install: error code 3"), "fragmentation refusal");
        check(InstallPolicy.spaceRefusal("ERROR CODE: 2\n"), "reserve refusal");
        check(!InstallPolicy.spaceRefusal("error code 20"), "must not confuse 20 with 2");
        check(!InstallPolicy.spaceRefusal("error code 1"), "other failures use fallback");
        List<Long> attempts = new ArrayList<>();
        for (long gb = 40; gb != 0; gb = InstallPolicy.smaller(gb)) attempts.add(gb);
        check(attempts.toString().equals("[40, 30, 22, 16, 14, 12, 10, 8, 6, 4, 2]"), "bounded retries through minimum");
        check(InstallPolicy.smaller(3) == 2 && InstallPolicy.smaller(2) == 0, "odd choice must still try 2 GB exactly once");
        check(InstallPolicy.chosenUserdata(InstallPolicy.DEFAULT_USERDATA_GIB, 70) == 16, "first selection leaves free space");
        check(InstallPolicy.chosenUserdata(12, 20) == 12, "storage refresh retains a custom choice");
        check(InstallPolicy.chosenUserdata(12, 8) == 8 && InstallPolicy.chosenUserdata(12, 1) == 0,
                "lower capacity clamps the choice and disables installation below the minimum");
        long free = 16_536_410_522L, image = 4_388_151_296L, reserve = 9_126_805_504L;
        check(InstallPolicy.maxUserdata(free, 0, image, reserve, false) == 2, "15.4 GiB on the 8.5 GiB reserve device");
        check(InstallPolicy.maxUserdata(free, 0, image, reserve, true) == 0, "temporary copy must also fit");
        check(InstallPolicy.maxUserdata(20 * InstallPolicy.GIB, 0, 4 * InstallPolicy.GIB, 5 * InstallPolicy.GIB, true) == 7,
                "staged install adjusts maximum before copying");
        check(InstallPolicy.command(image, 2, true, "/data/local/tmp/hakios.img").equals(
                "set -o pipefail; cat \"/data/local/tmp/hakios.img\" | gsi_tool install --no-reboot --gsi-size 4388151296 --userdata-size 2147483648"), "pipe and 64-bit arguments");
        check(InstallPolicy.failureSummary("create userdata  100% [32m[31m\rcreate system 100% \u001b[0m\nCould not commit live image data:\nEPIPE").equals(
                "Could not commit live image data:"), "show the primary failure without progress");
        check(InstallPolicy.isInstalled("installed\r\ndisabled\r\n")
                && !InstallPolicy.isInstalled("not installed\ninstalled: userdata_gsi"), "complete DSU status");
        check(InstallPolicy.allocationPercent("create userdata  37%") == 37, "allocation progress");
        check(InstallPolicy.systemPercent("write system  63%") == 63, "system progress");
        check(InstallPolicy.allocationPercent("write system 50%") == -1, "phase isolation");
        List<String> lines = new ArrayList<>();
        ProcessOutput records = new ProcessOutput(new ByteArrayInputStream("create userdata  5%\rcreate userdata  100%\r\nlast line".getBytes(StandardCharsets.UTF_8)), lines::add);
        Thread reader = new Thread(records);
        reader.start(); reader.join();
        check(lines.size() == 3 && lines.get(2).equals("last line"), "CR, CRLF and final unterminated line");
        Process child = new ProcessBuilder("sh", "-c", "exec 0<&-; i=0; while [ $i -lt 5000 ]; do echo diagnostic-padding >&2; i=$((i+1)); done; echo 'Could not start live image install: error code 3' >&2; echo stdout-complete; exit 1").start();
        ProcessOutput stdout = new ProcessOutput(child.getInputStream(), line -> { });
        ProcessOutput stderr = new ProcessOutput(child.getErrorStream(), line -> { });
        Thread out = new Thread(stdout), err = new Thread(stderr);
        out.start(); err.start();
        boolean broken = false;
        try { child.getOutputStream().write(new byte[1024 * 1024]); child.getOutputStream().close(); }
        catch (IOException expected) { broken = true; }
        int code = child.waitFor();
        out.join(); err.join();
        check(broken && code == 1, "early consumer exit must break pipe");
        check(stderr.text().length() > 32768 && InstallPolicy.spaceRefusal(stderr.text()), "late allocation error must survive full drain");
        check(stdout.text().contains("stdout-complete"), "collect stdout too");
        checkAbSlotBoot();
        checkDsuUpdate();
        checkBootImage();
        System.out.println("PASS: storage selection, retry bounds, error codes, phase progress, CR/LF records, full output, broken pipe, A/B one-shot boot, DSU in-place update and boot image arguments");
    }

    private static void entry(ByteArrayOutputStream out, String name, byte[] data) throws IOException {
        ByteBuffer head = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN);
        head.put(name.getBytes(StandardCharsets.US_ASCII)).position(16);
        head.putInt(data.length);
        out.write(head.array());
        out.write(data);
        out.write(new byte[-data.length & 15]);
    }

    private static byte[] unpack(byte[] image) throws IOException {
        int size = ByteBuffer.wrap(image).order(ByteOrder.LITTLE_ENDIAN).getInt(8);
        try (GZIPInputStream in = new GZIPInputStream(new ByteArrayInputStream(image, 2048, size - 5))) { return in.readAllBytes(); }
    }

    private static void checkBootImage() throws Exception {
        String id = "ab".repeat(32);
        check(BootImage.arguments("a=1 dsudata=auto epoch=5 dsudata_id=old hfs_wipe_damaged=1 z", id, false, 9)
                .equals("a=1 epoch=9 z dsudata=1 dsudata_id=" + id), "arguments of an installation replace the old ones");
        check(BootImage.arguments("x", id, true, 0).endsWith(" hfs_wipe_damaged=1"), "first start formats the data volume");
        expectThrows(() -> BootImage.arguments("x", "short", false, 0), "identity must be a SHA-256");
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        byte[] kernel = new byte[1000];
        for (int i = 0; i < kernel.length; i++) kernel[i] = (byte) (i * 7);
        entry(body, "kernel", kernel);
        entry(body, "cmdline", "dsudata=auto epoch=1 venus=2\0".getBytes(StandardCharsets.US_ASCII));
        entry(body, "usb-autoboot", new byte[]{'1', 0});
        body.write(new byte[24]);
        ByteBuffer blob = ByteBuffer.allocate((64 + 256 + 8 + body.size() + 15) & ~15).order(ByteOrder.LITTLE_ENDIAN);
        blob.putLong(16, 256);
        blob.position(320);
        blob.putInt(0x50554E58).putInt(body.size()).put(body.toByteArray());
        ByteArrayOutputStream packed = new ByteArrayOutputStream();
        try (GZIPOutputStream gzip = new GZIPOutputStream(packed)) { gzip.write(blob.array()); }
        packed.write("DTB!!".getBytes(StandardCharsets.US_ASCII));
        ByteBuffer image = ByteBuffer.allocate(2048 + ((packed.size() + 2047) & ~2047) + 2048).order(ByteOrder.LITTLE_ENDIAN);
        image.put("ANDROID!".getBytes(StandardCharsets.US_ASCII)).putInt(packed.size());
        image.putInt(16, 3).putInt(36, 2048).putInt(40, 1);
        image.position(2048);
        image.put(packed.toByteArray());
        image.position(image.capacity() - 2048);
        image.put(new byte[]{1, 2, 3});
        byte[] made = BootImage.forInstallation(image.array(), id, true, 77);
        check(BootImage.readArguments(made).equals("epoch=77 venus=2 dsudata=1 dsudata_id=" + id + " hfs_wipe_damaged=1"), "arguments in the new image");
        byte[] before = blob.array(), after = unpack(made);
        check(Arrays.equals(Arrays.copyOf(before, 320 + 8 + 24 + 1008), withSize(after, before)), "firmware and kernel unchanged");
        check(new String(after, StandardCharsets.US_ASCII).contains("usb-autoboot"), "entries after the arguments are kept");
        int size = ByteBuffer.wrap(made).order(ByteOrder.LITTLE_ENDIAN).getInt(8);
        check(new String(made, 2048 + size - 5, 5, StandardCharsets.US_ASCII).equals("DTB!!") && made[made.length - 2048] == 1, "device tree and ramdisk kept");
        byte[] damaged = image.array().clone();
        damaged[2048 + packed.size() / 2] ^= 1;
        boolean refused = false;
        try { BootImage.forInstallation(damaged, id, false, 1); } catch (IOException expected) { refused = true; }
        check(refused, "a damaged image is refused");
    }

    private static byte[] withSize(byte[] after, byte[] before) {
        byte[] result = Arrays.copyOf(after, 320 + 8 + 24 + 1008);
        System.arraycopy(before, 324, result, 324, 4);
        return result;
    }

    private static void checkAbSlotBoot() {
        check(AbSlotBoot.inactiveSuffix("_a").equals("_b"), "_a -> _b");
        check(AbSlotBoot.inactiveSuffix("_b").equals("_a"), "_b -> _a");
        check(AbSlotBoot.hasAndroidBootMagic("ANDROID!rest".getBytes(StandardCharsets.US_ASCII)), "valid ANDROID! magic");
        check(!AbSlotBoot.hasAndroidBootMagic("NOTBOOT!".getBytes(StandardCharsets.US_ASCII)), "reject bad magic");
        check(AbSlotBoot.flashCommand("/data/local/tmp/hakios.img", "/dev/block/sde37", "/dev/block/sde14")
                .equals("dd if=\"/data/local/tmp/hakios.img\" of=\"/dev/block/sde37\" bs=4096 conv=fsync"), "flash inactive slot");
        boolean rejectedSame = false;
        try {
            AbSlotBoot.flashCommand("/data/local/tmp/hakios.img", "/dev/block/sde14", "/dev/block/sde14");
        } catch (IllegalArgumentException expected) {
            rejectedSame = true;
        }
        check(rejectedSame, "must refuse flashing active slot");

        int blockSize = 4096, entCount = 64, entSize = 128;
        int tableBytes = entCount * entSize;
        byte[] priHdr = new byte[blockSize], bakHdr = new byte[blockSize];
        byte[] priEnt = new byte[tableBytes], bakEnt = new byte[tableBytes];
        long attrA = AbSlotBoot.packAttributes(0x11L, 3, 1, 7, 1, 0);
        long attrB = AbSlotBoot.packAttributes(0x22L, 0, 0, 0, 0, 0);
        writeEntry(priEnt, 13, entSize, "boot_a", attrA);
        writeEntry(priEnt, 36, entSize, "boot_b", attrB);
        writeEntry(priEnt, 1, entSize, "abl_a", 0);
        writeEntry(priEnt, 2, entSize, "abl_b", 0);
        writeEntry(priEnt, 3, entSize, "tz_a", 0);
        writeEntry(priEnt, 4, entSize, "tz_b", 0);
        writeEntry(priEnt, 5, entSize, "modem_a", 0);
        writeEntry(priEnt, 6, entSize, "modem_b", 0);
        writeEntry(priEnt, 7, entSize, "misc", 0);
        byte[] unused = {(byte) 0xd4, 0x6c, 0x03, 0x77, (byte) 0xd5, 0x03, (byte) 0xbb, 0x42,
                (byte) 0x8e, (byte) 0xd1, 0x37, (byte) 0xe5, (byte) 0xa8, (byte) 0x8b, (byte) 0xaa, 0x34};
        int[] ofA = {13, 1, 3, 5}, ofB = {36, 2, 4, 6};
        for (int i = 0; i < 4; i++) {
            priEnt[ofA[i] * entSize] = (byte) (0x20 + i);
            System.arraycopy(unused, 0, priEnt, ofB[i] * entSize, 16);
        }
        priEnt[7 * entSize] = 0x55;
        System.arraycopy(priEnt, 0, bakEnt, 0, tableBytes);
        int entCrc = AbSlotBoot.crc32(priEnt, 0, tableBytes);
        writeHdr(priHdr, 1L, 127L, 2L, entCount, entSize, entCrc);
        writeHdr(bakHdr, 127L, 1L, 125L, entCount, entSize, entCrc);

        check(AbSlotBoot.typesValid(priEnt, entCount, entSize, "_a") && !AbSlotBoot.typesValid(priEnt, entCount, entSize, "_b"), "types belong to the active slot");
        check(AbSlotBoot.firmware(priEnt, entCount, entSize).equals(java.util.Arrays.asList("xbl", "xbl_config", "abl", "tz")), "firmware to compare");
        AbSlotBoot.prepareOneShotGpt(priHdr, priEnt, bakHdr, bakEnt, blockSize, 127L, "_a");
        for (int i = 0; i < 4; i++)
            check(priEnt[ofB[i] * entSize] == (byte) (0x20 + i) && priEnt[ofA[i] * entSize] == unused[0], "types follow the slot");
        check(priEnt[7 * entSize] == 0x55, "a partition without slots keeps its type");
        check(AbSlotBoot.typesValid(priEnt, entCount, entSize, "_b"), "the bootloader accepts the other slot");
        check(java.util.Arrays.equals(priEnt, bakEnt), "both tables are the same");
        byte[] mixed = priEnt.clone(), mixedHdr = priHdr.clone();
        AbSlotBoot.wr64(mixed, 13 * entSize + 48, attrA);
        AbSlotBoot.wr64(mixed, 36 * entSize + 48, attrB);
        writeHdr(mixedHdr, 1L, 127L, 2L, entCount, entSize, AbSlotBoot.crc32(mixed, 0, tableBytes));
        boolean rejectedTypes = false;
        try { AbSlotBoot.prepareOneShotGpt(mixedHdr, mixed, bakHdr, bakEnt, blockSize, 127L, "_a"); }
        catch (IllegalStateException expected) { rejectedTypes = true; }
        check(rejectedTypes, "types of the wrong slot are refused");
        long newA = AbSlotBoot.rd64(priEnt, 13 * entSize + 48);
        long newB = AbSlotBoot.rd64(priEnt, 36 * entSize + 48);
        check(((newA >>> 48) & 0xFFL) == 0x7AL && (newA & ~AbSlotBoot.ATTR_ALL_MASK) == 0x11L, "boot_a preserved as valid fallback");
        check(((newB >>> 48) & 0xFFL) == 0x0FL && (newB & ~AbSlotBoot.ATTR_ALL_MASK) == 0x22L, "boot_b armed as one-shot");
        check(AbSlotBoot.rd64(bakEnt, 13 * entSize + 48) == newA && AbSlotBoot.rd64(bakEnt, 36 * entSize + 48) == newB, "backup entries updated");
        int newEntCrc = AbSlotBoot.crc32(priEnt, 0, tableBytes);
        check(AbSlotBoot.rd32(priHdr, 88) == newEntCrc && AbSlotBoot.rd32(bakHdr, 88) == newEntCrc, "both headers updated entries CRC32");

        check(AbSlotBoot.resolveLun("/dev/block/sde14").equals("/dev/block/sde"), "resolve UFS LUN");
        check(AbSlotBoot.resolveLun("/dev/block/sde37").equals("/dev/block/sde"), "resolve UFS LUN target");
        boolean rejectedBadLun = false;
        try {
            AbSlotBoot.resolveLun("/dev/block/sde");
        } catch (IllegalArgumentException expected) {
            rejectedBadLun = true;
        }
        check(rejectedBadLun, "must reject device without partition number");
        check(AbSlotBoot.detectBlockSize(null, priHdr) == 4096, "detect 4096-byte GPT");
        byte[] pri512 = new byte[512];
        AbSlotBoot.wr64(pri512, 0, AbSlotBoot.GPT_SIGNATURE);
        check(AbSlotBoot.detectBlockSize(pri512, new byte[4096]) == 512, "detect 512-byte GPT");
        check(AbSlotBoot.readBlockCommand("/dev/block/sde", 4096, 1L, 1L)
                .equals("dd if=\"/dev/block/sde\" bs=4096 skip=1 count=1 2>/dev/null"), "read GPT block command");
        check(AbSlotBoot.writeBlockCommand("/data/local/tmp/hakios-gpt.bin", "/dev/block/sde", 4096, 127L, 1L)
                .equals("dd if=\"/data/local/tmp/hakios-gpt.bin\" of=\"/dev/block/sde\" bs=4096 seek=127 count=1 conv=notrunc,fsync"), "write GPT block command");
        check(AbSlotBoot.bootLunForSuffix("_a") == 1 && AbSlotBoot.bootLunForSuffix("_b") == 2, "UFS boot LUN mapping");
        String bootLunCmd = AbSlotBoot.setBootLunCommand("/data/app/lib/arm64/libhakios_bootlun.so", "/dev/block/sdc2", 2);
        check(AbSlotBoot.readBootLunCommand("/data/app/lib/arm64/libhakios_bootlun.so", "/dev/block/sdc2").endsWith("libhakios_bootlun.so\" \"/dev/$sg\""), "UFS boot LUN read command");
        check(AbSlotBoot.compareFirmwareCommand("/dev/block/by-name", java.util.Arrays.asList("xbl", "abl")).equals("for n in xbl abl; do s=$(blockdev --getsize64 \"/dev/block/by-name/${n}_a\") t=$(blockdev --getsize64 \"/dev/block/by-name/${n}_b\") && cmp -s -n $((s < t ? s : t)) \"/dev/block/by-name/${n}_a\" \"/dev/block/by-name/${n}_b\" || echo \"$n\"; done"), "firmware compare command");
        check(bootLunCmd.contains("/sys/block/sdc/device/scsi_generic")
                && bootLunCmd.contains("\"/data/app/lib/arm64/libhakios_bootlun.so\" \"/dev/$sg\" 2")
                && bootLunCmd.contains("was not switched"), "UFS boot LUN switch command");
    }

    private static void writeEntry(byte[] table, int idx, int entSize, String name, long attrs) {
        int off = idx * entSize;
        AbSlotBoot.wr64(table, off + 48, attrs);
        for (int i = 0; i < name.length(); i++) {
            table[off + 56 + i * 2] = (byte) name.charAt(i);
            table[off + 56 + i * 2 + 1] = 0;
        }
    }

    private static void writeHdr(byte[] hdr, long myLba, long altLba, long entLba, int cnt, int sz, int entCrc) {
        AbSlotBoot.wr64(hdr, 0, AbSlotBoot.GPT_SIGNATURE);
        AbSlotBoot.wr32(hdr, 8, 0x00010000);
        AbSlotBoot.wr32(hdr, 12, 92);
        AbSlotBoot.wr64(hdr, 24, myLba);
        AbSlotBoot.wr64(hdr, 32, altLba);
        AbSlotBoot.wr64(hdr, 72, entLba);
        AbSlotBoot.wr32(hdr, 80, cnt);
        AbSlotBoot.wr32(hdr, 84, sz);
        AbSlotBoot.wr32(hdr, 88, entCrc);
        AbSlotBoot.wr32(hdr, 16, 0);
        AbSlotBoot.wr32(hdr, 16, AbSlotBoot.crc32(hdr, 0, 92));
    }

    private static void checkDsuUpdate() {
        check(DsuUpdate.resolveActiveSlot("dsu\r\n", "").equals("dsu"), "active slot from file");
        check(DsuUpdate.resolveActiveSlot("", "/metadata/gsi/dsu/dsu/lp_metadata\n").equals("dsu"), "active slot fallback");
        check(DsuUpdate.lpMetadataPath("dsu").equals("/metadata/gsi/dsu/dsu/lp_metadata"), "lp_metadata path");
        expectThrows(() -> DsuUpdate.resolveActiveSlot("", "/metadata/gsi/dsu/a/lp_metadata\n/metadata/gsi/dsu/b/lp_metadata\n"), "reject ambiguous slots");
        expectThrows(() -> DsuUpdate.resolveActiveSlot("../evil", ""), "reject path traversal slot");
        expectThrows(() -> DsuUpdate.lpMetadataPath("dsu;id"), "reject shell metacharacters in slot");

        long devSize = 64L * 1024 * 1024;
        long[][] sysExtents = new long[][]{{2048L, 256L}, {4096L, 128L}};
        long[][] dataExtents = new long[][]{{8192L, 512L}};
        byte[] validLp = buildLpMetadata(devSize, "userdata",
                new String[]{"system_gsi", "userdata_gsi"},
                new long[][][]{sysExtents, dataExtents});

        DsuUpdate.Metadata meta = DsuUpdate.parseLpMetadata(validLp);
        check(meta.devSize == devSize, "parsed userdata devSize");
        check(meta.systemSize == (256L + 128L) * 512L, "parsed system_gsi size");
        check(meta.userdataSize == 512L * 512L, "parsed userdata_gsi size");
        check(meta.systemExtents.size() == 2 && meta.userdataExtents.size() == 1, "parsed extent counts");

        DsuUpdate.Plan fullPlan = DsuUpdate.buildPlan(meta, meta.systemSize);
        check(fullPlan.writes.size() == 2, "full plan spans both system extents");
        check(fullPlan.writes.get(0).skipBlocks == 0 && fullPlan.writes.get(0).seekBlocks == 256 && fullPlan.writes.get(0).countBlocks == 32, "first write op");
        check(fullPlan.writes.get(1).skipBlocks == 32 && fullPlan.writes.get(1).seekBlocks == 512 && fullPlan.writes.get(1).countBlocks == 16, "second write op");

        DsuUpdate.Plan partialPlan = DsuUpdate.buildPlan(meta, 40L * 4096L);
        check(partialPlan.writes.size() == 2 && partialPlan.writes.get(1).countBlocks == 8, "smaller image trims last extent");

        DsuUpdate.Plan singleExtentPlan = DsuUpdate.buildPlan(meta, 20L * 4096L);
        check(singleExtentPlan.writes.size() == 1 && singleExtentPlan.writes.get(0).countBlocks == 20, "image fits in first extent");

        expectThrows(() -> DsuUpdate.buildPlan(meta, meta.systemSize + 4096L), "reject image larger than system_gsi");
        expectThrows(() -> DsuUpdate.buildPlan(meta, 4097L), "reject unaligned image size");
        expectThrows(() -> DsuUpdate.buildPlan(meta, 0L), "reject zero image size");

        DsuUpdate.verifyDeviceSize(devSize, meta.devSize);
        expectThrows(() -> DsuUpdate.verifyDeviceSize(devSize + 4096L, meta.devSize), "reject mismatched userdata size");

        String ddCmd = DsuUpdate.writeExtentCommand("/data/local/tmp/hakios.img", fullPlan.writes.get(1));
        check(ddCmd.equals("dd if=\"/data/local/tmp/hakios.img\" of=\"/dev/block/by-name/userdata\" bs=4096 skip=32 seek=512 count=16 conv=notrunc,fsync"), "dd extent command");
        expectThrows(() -> DsuUpdate.writeExtentCommand("/tmp/bad path", fullPlan.writes.get(0)), "reject unsafe image path");

        byte[] badGeomHash = validLp.clone();
        badGeomHash[4] ^= 1;
        expectThrows(() -> DsuUpdate.parseLpMetadata(badGeomHash), "reject corrupted geometry");

        byte[] badHeaderHash = validLp.clone();
        badHeaderHash[DsuUpdate.LP_HEADER_OFFSET + 4] ^= 1;
        expectThrows(() -> DsuUpdate.parseLpMetadata(badHeaderHash), "reject corrupted header");

        byte[] badTableHash = validLp.clone();
        badTableHash[DsuUpdate.LP_HEADER_OFFSET + 128] ^= 1;
        expectThrows(() -> DsuUpdate.parseLpMetadata(badTableHash), "reject corrupted tables");

        byte[] noUserdata = buildLpMetadata(devSize, "userdata",
                new String[]{"system_gsi"}, new long[][][]{sysExtents});
        expectThrows(() -> DsuUpdate.parseLpMetadata(noUserdata), "reject missing userdata_gsi");

        byte[] overlapping = buildLpMetadata(devSize, "userdata",
                new String[]{"system_gsi", "userdata_gsi"},
                new long[][][]{{{2048L, 256L}}, {{2176L, 256L}}});
        expectThrows(() -> DsuUpdate.parseLpMetadata(overlapping), "reject overlapping extents");

        byte[] unaligned = buildLpMetadata(devSize, "userdata",
                new String[]{"system_gsi", "userdata_gsi"},
                new long[][][]{{{2052L, 256L}}, {{8192L, 256L}}});
        expectThrows(() -> DsuUpdate.parseLpMetadata(unaligned), "reject unaligned extent");
    }

    private static void expectThrows(Runnable action, String reason) {
        boolean threw = false;
        try {
            action.run();
        } catch (RuntimeException expected) {
            threw = true;
        }
        check(threw, reason);
    }

    private static byte[] buildLpMetadata(long devSize, String devName, String[] partNames, long[][][] partExtents) {
        int pn = partNames.length;
        int en = 0;
        for (long[][] extList : partExtents) en += extList.length;
        int partTableSize = pn * DsuUpdate.LP_PARTITION_DESC_SIZE;
        int extTableSize = en * DsuUpdate.LP_EXTENT_DESC_SIZE;
        int devTableSize = DsuUpdate.LP_BLOCK_DEVICE_DESC_SIZE;
        int ts = partTableSize + extTableSize + devTableSize;
        int hs = 128;
        byte[] raw = new byte[DsuUpdate.LP_HEADER_OFFSET + hs + ts];

        AbSlotBoot.wr32(raw, 0, DsuUpdate.LP_GEOMETRY_MAGIC);
        AbSlotBoot.wr32(raw, 4, DsuUpdate.LP_GEOMETRY_SIZE);
        byte[] geomHash = DsuUpdate.sha256(raw, 0, DsuUpdate.LP_GEOMETRY_SIZE);
        System.arraycopy(geomHash, 0, raw, 8, 32);

        int tOff = DsuUpdate.LP_HEADER_OFFSET + hs;
        int po = 0;
        int eo = partTableSize;
        int doff = partTableSize + extTableSize;

        int extCursor = 0;
        for (int i = 0; i < pn; i++) {
            int pOff = tOff + po + i * DsuUpdate.LP_PARTITION_DESC_SIZE;
            byte[] nb = partNames[i].getBytes(StandardCharsets.US_ASCII);
            System.arraycopy(nb, 0, raw, pOff, nb.length);
            AbSlotBoot.wr32(raw, pOff + 40, extCursor);
            AbSlotBoot.wr32(raw, pOff + 44, partExtents[i].length);
            for (long[] ext : partExtents[i]) {
                int eOff = tOff + eo + extCursor * DsuUpdate.LP_EXTENT_DESC_SIZE;
                AbSlotBoot.wr64(raw, eOff, ext[1]);
                AbSlotBoot.wr32(raw, eOff + 8, 0);
                AbSlotBoot.wr64(raw, eOff + 12, ext[0]);
                AbSlotBoot.wr32(raw, eOff + 20, 0);
                extCursor++;
            }
        }

        int devOff = tOff + doff;
        AbSlotBoot.wr64(raw, devOff, 2048L);
        AbSlotBoot.wr64(raw, devOff + 16, devSize);
        byte[] dn = devName.getBytes(StandardCharsets.US_ASCII);
        System.arraycopy(dn, 0, raw, devOff + 24, dn.length);

        int hOff = DsuUpdate.LP_HEADER_OFFSET;
        AbSlotBoot.wr32(raw, hOff, DsuUpdate.LP_HEADER_MAGIC);
        AbSlotBoot.wr32(raw, hOff + 8, hs);
        AbSlotBoot.wr32(raw, hOff + 44, ts);
        byte[] tableHash = DsuUpdate.sha256(raw, tOff, ts);
        System.arraycopy(tableHash, 0, raw, hOff + 48, 32);
        AbSlotBoot.wr32(raw, hOff + 80, po);
        AbSlotBoot.wr32(raw, hOff + 84, pn);
        AbSlotBoot.wr32(raw, hOff + 88, DsuUpdate.LP_PARTITION_DESC_SIZE);
        AbSlotBoot.wr32(raw, hOff + 92, eo);
        AbSlotBoot.wr32(raw, hOff + 96, en);
        AbSlotBoot.wr32(raw, hOff + 100, DsuUpdate.LP_EXTENT_DESC_SIZE);
        AbSlotBoot.wr32(raw, hOff + 116, doff);
        AbSlotBoot.wr32(raw, hOff + 120, 1);
        AbSlotBoot.wr32(raw, hOff + 124, DsuUpdate.LP_BLOCK_DEVICE_DESC_SIZE);

        byte[] hdrHash = DsuUpdate.sha256(raw, hOff, hs);
        System.arraycopy(hdrHash, 0, raw, hOff + 12, 32);
        return raw;
    }
}
