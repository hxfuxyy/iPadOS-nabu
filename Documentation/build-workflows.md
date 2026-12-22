# Build workflows

GitHub Actions runs two workflows:

- `check.yml`: the source checks and host tests, on every push and pull request.
- `build-apk.yml`: builds the Android installer when its sources change and keeps the APK for three days.

Neither builds iPadOS. The kernel and the system images are built only on your own computer: see [Building](../guide/English/building.md).
