#!/usr/bin/env python3
"""Compile the production MSS protocol handlers with fake transport and firmware I/O."""
import os
from pathlib import Path
import subprocess
import tempfile


def main():
    workbench = Path(__file__).resolve().parent
    board = workbench.parent / "drivers" / "board"
    source = (board / "mpss.c").read_text()
    frame = (board / "qrtr_frame.h").read_text()

    def section(start, end):
        return source[source.index(start):source.index(end, source.index(start))]

    handlers = (
        section("static void\nlog_crash_reason(", "static void\nshow_crash_reason(")
        + section("static bool\nwcn3990_power(", '#include "wcn3990_wlfw.h"')
        + section("#define RMTFS_SERVICE", "static unsigned\nrmtfs_load")
        .replace("static vm_offset_t ", "static uintptr_t ")
        + section("static const uint8_t *\nqmi_tlv(", "/* Our service announced to a node")
        + section("#define TFTP_RRQ", "/* ---- the IPA's QMI handshake")
        + section("/* The control port tracks", "/* A message from the channel")
        + section("static void\nqrtr_announce(", "static void tftp_receive(")
    )
    with tempfile.TemporaryDirectory(prefix="wcn3990-services-") as tmp:
        inc = Path(tmp) / "handlers.inc"
        inc.write_text(handlers)
        (Path(tmp) / "qrtr_control.inc").write_text(
            frame[frame.index("#define QRTR_US"):frame.index("enum qrtr_frame_result")]
        )
        (Path(tmp) / "shutdown.inc").write_text(
            section("/* Asked to stop, then shut down", "/* ---- step 4:")
            + section("static bool\nsteps_over(", "/* When the run ends in order")
            + section("static void\nrun_steps(", "/*\n * Wait for firmware on the root")
        )
        flags = [
            os.environ.get("CC", "clang"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
            "-Wno-unused-function", "-Wno-unused-variable", "-Wno-format",
            "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", str(board), "-I", tmp,
        ]
        for test in ("wcn3990_services_test", "wcn3990_shutdown_test", "wcn3990_scan_test"):
            binary = Path(tmp) / test
            subprocess.run(flags + [str(workbench / f"{test}.c"), "-o", str(binary)], check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    main()
