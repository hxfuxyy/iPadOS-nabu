#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace hakios::metal {

struct MetalFunction {
    enum Type : uint8_t { kVertex = 0, kFragment = 1, kKernel = 2, kUnqualified = 3, kVisible = 4, kExtern = 5,
                          kIntersection = 6, kNoType = 255 };
    std::string name;
    uint8_t type = kNoType;
    uint16_t air[4] = {};
    uint64_t moduleOffset = 0;
    uint64_t moduleSize = 0;
};

class MetalLibrary {
public:
    bool parse(const uint8_t* data, size_t size, bool includeAliases = false);

    const std::string& why() const { return why_; }
    const std::vector<MetalFunction>& functions() const { return functions_; }
    uint16_t version(int i) const { return version_[i]; }
    const MetalFunction* find(std::string_view name) const;

    bool bitcode(const MetalFunction& f, const uint8_t** bytes, uint64_t* length) const;

private:
    bool refuse(const char* why) {
        why_ = why;
        functions_.clear();
        return false;
    }
    const uint8_t* data_ = nullptr;
    size_t size_ = 0;
    uint16_t version_[2] = {};
    std::vector<MetalFunction> functions_;
    std::string why_;
};

}
