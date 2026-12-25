// SPDX-License-Identifier: GPL-3.0-or-later
// fetch-appleaccount OUTPUT: macOS 27.0.1's AppleAccount out of Apple's restore image, by HTTP ranges (55 MB). build.sh checks
// its SHA-256. The same steps as hakios-nacd's (nacd.mm), on the computer that builds.
#include <cstdio>
#include <fstream>

#include "assets/dyld_export.h"
#include "assets/sap_archive.h"
#include "assets/sap_remote.h"
#include "assets/sap_system_os.h"
#include "platform/host/host_platform.h"

int main(int argc, char** argv) {
  if (argc != 2) return 2;
  try {
    ipa::host::ensure_curl_client();
    auto restore = ipa::assets::detail::PinnedRestore::open();
    auto system_os = ipa::assets::detail::SystemOsCache::open(restore);
    ipa::Bytes image = ipa::assets::detail::export_image(
        system_os, "/System/Library/PrivateFrameworks/AppleAccount.framework/Versions/A/AppleAccount");
    std::ofstream out(argv[1], std::ios::binary);
    out.write(reinterpret_cast<const char*>(image.data()), static_cast<std::streamsize>(image.size()));
    out.close();
    return out ? 0 : 1;
  } catch (const std::exception& e) {
    std::fprintf(stderr, "fetch-appleaccount: %s\n", e.what());
    return 1;
  }
}
