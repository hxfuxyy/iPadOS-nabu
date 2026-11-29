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
        // Exercise the reported failure: the consumer exits before stdin completes; the useful
        // error is late on stderr, beyond the old 32 KiB capture limit. Join BOTH readers first.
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
        System.out.println("PASS: storage selection, retry bounds, error codes, phase progress, CR/LF records, full output and broken pipe");
    }
}
