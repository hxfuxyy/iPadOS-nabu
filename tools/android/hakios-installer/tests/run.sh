#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
mkdir -p build/checks
javac --release 11 -d build/checks src/org/hakios/installer/InstallPolicy.java src/org/hakios/installer/ProcessOutput.java src/org/hakios/installer/AbSlotBoot.java src/org/hakios/installer/DsuUpdate.java src/org/hakios/installer/BootImage.java tests/InstallerChecks.java
java -cp build/checks org.hakios.installer.InstallerChecks
