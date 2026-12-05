package org.hakios.installer;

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
        System.out.println("PASS: storage selection, retry bounds, error codes, phase progress, CR/LF records, full output, broken pipe and A/B one-shot boot");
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
        System.arraycopy(priEnt, 0, bakEnt, 0, tableBytes);
        int entCrc = AbSlotBoot.crc32(priEnt, 0, tableBytes);
        writeHdr(priHdr, 1L, 127L, 2L, entCount, entSize, entCrc);
        writeHdr(bakHdr, 127L, 1L, 125L, entCount, entSize, entCrc);

        AbSlotBoot.prepareOneShotGpt(priHdr, priEnt, bakHdr, bakEnt, blockSize, 127L, "_a");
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
        check(bootLunCmd.contains("/sys/block/sdc/device/scsi_generic")
                && bootLunCmd.contains("\"/data/app/lib/arm64/libhakios_bootlun.so\" \"/dev/$sg\" 2")
                && bootLunCmd.contains("boot_lun_enabled"), "UFS boot LUN switch command");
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
}
