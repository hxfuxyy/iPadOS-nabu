#include "hakios-metal/boot_args.h"
#include "boot_args.hpp"

#include <cstdio>
#include <unordered_set>
#include <vector>

#ifdef __APPLE__
#include <sys/sysctl.h>
#endif

namespace {
constexpr size_t fileLimit = 4096;
constexpr char whitespace[] = " \t\r\n\v\f";

std::string readArgsFile(const char *path) {
    FILE *file = std::fopen(path, "rb");
    if (file == nullptr) return {};

    char buffer[fileLimit + 1];
    const size_t size = std::fread(buffer, 1, sizeof(buffer), file);
    const bool complete = size <= fileLimit && std::feof(file) && !std::ferror(file);
    std::fclose(file);
    if (!complete) return {};

    std::string_view args(buffer, size);
    return args.find('\0') == args.npos ? std::string(args) : std::string();
}

std::vector<std::string_view> tokens(std::string_view args) {
    std::vector<std::string_view> result;
    while (true) {
        const size_t start = args.find_first_not_of(whitespace);
        if (start == args.npos) break;
        args.remove_prefix(start);
        const size_t end = args.find_first_of(whitespace);
        result.push_back(args.substr(0, end));
        if (end == args.npos) break;
        args.remove_prefix(end);
    }
    return result;
}

std::string_view keyOf(std::string_view token) {
    return token.substr(0, token.find('='));
}

void appendToken(std::string &args, std::string_view token) {
    if (!args.empty()) args += ' ';
    args += token;
}

std::string kernelBootArgs() {
#ifdef __APPLE__
    char args[1024] = {};
    size_t size = sizeof(args) - 1;
    if (sysctlbyname("kern.bootargs", args, &size, nullptr, 0) == 0) return args;
#endif
    return {};
}
}

std::string hakios::metal::loadBootArgs(std::string_view bootArgs, const char *systemPath, const char *privatePath) {
    const auto systemArgs = readArgsFile(systemPath);
    const auto privateArgs = readArgsFile(privatePath);
    std::string merged;
    std::unordered_set<std::string_view> overrides;

    for (const auto *args : {&privateArgs, &systemArgs}) {
        const auto arguments = tokens(*args);
        for (auto token = arguments.rbegin(); token != arguments.rend(); ++token) {
            if (overrides.insert(keyOf(*token)).second) appendToken(merged, *token);
        }
    }
    if (merged.empty()) return std::string(bootArgs);

    for (const auto token : tokens(bootArgs)) {
        if (overrides.count(keyOf(token)) == 0) appendToken(merged, token);
    }
    return merged;
}

const char *hakios_metal_boot_args(void) {
    static const auto args = hakios::metal::loadBootArgs(
        kernelBootArgs(), "/hakios/etc/metal.args", "/private/var/hakios/metal.args");
    return args.c_str();
}
