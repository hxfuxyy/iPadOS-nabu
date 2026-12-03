#include "test.hpp"
#include "../src/boot_args.hpp"

#include <cstdlib>
#include <fstream>
#include <unistd.h>

using hakios::metal::loadBootArgs;

namespace {
struct ArgsFiles {
    char directory[sizeof("/tmp/metal-args-XXXXXX")] = "/tmp/metal-args-XXXXXX";
    std::string systemPath, privatePath;

    ArgsFiles() {
        if (mkdtemp(directory)) {
            systemPath = std::string(directory) + "/system.args";
            privatePath = std::string(directory) + "/private.args";
        }
    }

    ~ArgsFiles() {
        if (systemPath.empty()) return;
        unlink(systemPath.c_str());
        unlink(privatePath.c_str());
        rmdir(directory);
    }

    std::string load(std::string_view bootArgs) const {
        return loadBootArgs(bootArgs, systemPath.c_str(), privatePath.c_str());
    }
};

bool writeArgs(const std::string &path, std::string_view contents) {
    std::ofstream file(path);
    file << contents;
    file.close();
    return file.good();
}
}

TEST(boot_args_absent_files_preserve_kernel_string) {
    const ArgsFiles files;
    CHECK(!files.systemPath.empty());
    const std::string boot = "  metal_fps=passes  metal_fps=passlog metal_noubwc ";
    CHECK(files.load(boot) == boot);
    CHECK(files.load("").empty());
}

TEST(boot_args_kernel_overrides_system_and_preserves_other_keys) {
    const ArgsFiles files;
    CHECK(writeArgs(files.systemPath, "metal_draw_state=0\n\tmetal_gmem=1\r\n"));
    const auto args = files.load("metal_draw_state=1 metal_draw_state_groups=1 metal_defer=1");
    CHECK(args.find("metal_draw_state=1") != args.npos);
    CHECK(args.find("metal_draw_state=0") == args.npos);
    CHECK(args.find("metal_draw_state_groups=1") != args.npos);
    CHECK(args.find("metal_gmem=1") != args.npos);
    CHECK(args.find("metal_defer=1") != args.npos);
    CHECK(args.find_first_of("\t\r\n") == args.npos);
}

TEST(boot_args_private_overrides_system_and_kernel) {
    const ArgsFiles files;
    CHECK(writeArgs(files.systemPath, "metal_fps=passes metal_ubwc_rt=0 metal_gmem=1"));
    CHECK(writeArgs(files.privatePath, "metal_fps=draws\nmetal_ubwc_rt=1\nmetal_fps=sample"));
    const auto args = files.load("metal_fps=timeline metal_fps=passlog metal_ubwc_rt=0");
    CHECK(args.find("metal_fps=sample") != args.npos);
    CHECK(args.find("metal_fps=passes") == args.npos);
    CHECK(args.find("metal_fps=draws") == args.npos);
    CHECK(args.find("metal_fps=timeline") == args.npos);
    CHECK(args.find("metal_fps=passlog") == args.npos);
    CHECK(args.find("metal_ubwc_rt=1") != args.npos);
    CHECK(args.find("metal_ubwc_rt=0") == args.npos);
    CHECK(args.find("metal_gmem=1") != args.npos);
}

TEST(boot_args_private_file_supports_bare_flags_and_explicit_zero) {
    const ArgsFiles files;
    CHECK(writeArgs(files.privatePath, "metal_noubwc\nmetal_ubwc_rt=0"));
    const auto args = files.load("metal_noubwc=1 metal_ubwc_rt=1");
    CHECK(args.find("metal_noubwc") != args.npos);
    CHECK(args.find("metal_noubwc=") == args.npos);
    CHECK(args.find("metal_ubwc_rt=0") != args.npos);
    CHECK(args.find("metal_ubwc_rt=1") == args.npos);
}

TEST(boot_args_file_size_limit_ignores_oversize_file) {
    const ArgsFiles files;
    CHECK(writeArgs(files.systemPath, "metal_draw_state=1"));
    std::string contents = "metal_draw_state=0";
    contents.resize(4096, ' ');
    CHECK(writeArgs(files.privatePath, contents));
    CHECK(files.load("") == "metal_draw_state=0");
    contents += "metal_defer=1";
    CHECK(writeArgs(files.privatePath, contents));
    CHECK(files.load("") == "metal_draw_state=1");
}
