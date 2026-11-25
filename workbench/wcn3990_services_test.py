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
    station = (board / "wcn3990_station.h").read_text()

    def station_section(start, end):
        first = station.index(start)
        return station[first:station.index(end, first)]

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
        for name, first, last in (
            ("auth_state", "#define WCN3990_PEER_WORDS", "_Static_assert("),
            ("auth_htt", "static void\nwcn3990_auth_htt_event", "static void\nwcn3990_auth_wmi_event"),
            ("htt_rx_ring", "_Static_assert(WCN3990_HTT_FILL ==", "static void\nwcn3990_station_rx"),
            ("auth_wmi", "static void\nwcn3990_auth_debug_event(",
             "static bool\nwcn3990_pdev_param"),
            ("auth_probe", "static int\nwcn3990_vdev_wait", "static int\nwcn3990_join_auth_channel"),
        ):
            body = station_section(first, last)
            (Path(tmp) / f"{name}.inc").write_text(body)
        flags = [
            os.environ.get("CC", "clang"), "-std=gnu11", "-Wall", "-Wextra", "-Werror",
            "-Wno-unused-function", "-Wno-unused-variable", "-Wno-format",
            "-g", "-fsanitize=address,undefined", "-fno-sanitize-recover=all",
            "-I", str(board), "-I", tmp,
        ]
        for test in ("wcn3990_services_test", "wcn3990_shutdown_test", "wcn3990_scan_test", "wcn3990_mlme_test",
                     "wcn3990_auth_test", "wcn3990_htt_rx_test", "wcn3990_wpa_test"):
            binary = Path(tmp) / test
            subprocess.run(flags + [str(workbench / f"{test}.c"), "-o", str(binary)], check=True)
            subprocess.run([binary], check=True)


if __name__ == "__main__":
    main()
