# Build workflows

GitHub Actions runs the source checks and host tests in `check.yml`. The Android installer workflow builds the open-source APK and retains it as a workflow artifact for three days.

Build the kernel, APFS images, and UEFI locally using the [one-command build](../guide/English/building.md). Apple software and proprietary device inputs are acquired locally by the user, and generated images remain local.
