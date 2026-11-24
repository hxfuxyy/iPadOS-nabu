/* SPDX-License-Identifier: MIT */
#include "hakios-metal/render.hpp"

#include "hakios-metal/a6xx.hpp"

namespace hakios::metal::render {

namespace {

constexpr uint8_t kVaryingSlotPos = 0;
constexpr uint8_t kVaryingSlotVar0 = 32;
constexpr uint8_t kVaryingSlotPsiz = 12;
constexpr uint8_t kVaryingSlotPntc = 25;

constexpr uint32_t kInterpFlat = 1;
constexpr uint32_t kInterpZero = 2;
constexpr uint32_t kInterpOne = 3;
constexpr uint32_t kPsReplS = 1;
constexpr uint32_t kPsReplT = 2;

std::string slotName(uint8_t slot) {
    if (slot == kVaryingSlotPos) return "POS";
    if (slot >= kVaryingSlotVar0) return "VAR" + std::to_string(slot - kVaryingSlotVar0);
    return "slot " + std::to_string(slot);
}

uint32_t lastBit(uint32_t mask) {
    uint32_t n = 0;
    while (mask != 0) {
        n++;
        mask >>= 1;
    }
    return n;
}

int findOutput(const Stage& vs, uint8_t slot) {
    for (uint32_t j = 0; j < vs.numOutputs; j++) {
        if (vs.outputs[j].slot == slot) return int(j);
    }
    return -1;
}

bool linkAdd(Linkage& l, uint8_t slot, uint32_t regid, uint8_t compmask, uint8_t loc) {
    for (uint32_t j = 0; j < lastBit(compmask); j++) {
        uint32_t comploc = loc + j;
        l.varmask[comploc / 32] |= 1u << (comploc % 32);
    }
    uint32_t end = loc + lastBit(compmask);
    if (end > l.maxLoc) l.maxLoc = end;
    if (regid != a6xx::kRegidNone) {
        if (l.cnt >= kMaxStageOutputs) return false;
        l.var[l.cnt] = Linkage::Var{slot, uint8_t(regid), compmask, loc};
        l.cnt++;
    }
    return true;
}

bool refuse(std::string* why, const std::string& text) {
    if (why != nullptr) *why = text;
    return false;
}

}

bool link(const Stage& vs, const Stage& fs, Linkage* out, std::string* why) {
    if (vs.kind != kStageVertex) return refuse(why, std::string(vs.k.name ? vs.k.name : "the first stage") + " is not a vertex stage");
    if (fs.kind != kStageFragment) return refuse(why, std::string(fs.k.name ? fs.k.name : "the second stage") + " is not a fragment stage");
    Linkage l{};
    for (uint32_t j = 0; j < fs.numInputs; j++) {
        const StageInput& in = fs.inputs[j];
        if (in.compmask == 0 || !in.bary) continue;
        if (in.inloc >= fs.totalIn) continue;
        if (in.slot == kVaryingSlotPntc) {
            if (!linkAdd(l, in.slot, a6xx::kRegidNone, in.compmask, in.inloc)) {
                return refuse(why, "the link holds " + std::to_string(kMaxStageOutputs) + " entries and the fragment stage reads more varyings than that");
            }
            uint32_t loc = in.inloc;
            const uint32_t repl[2] = {kPsReplS, kPsReplT}, interp[2] = {kInterpZero, kInterpOne};
            for (uint32_t c = 0; c < 4; c++) {
                if (((in.compmask >> c) & 1) == 0) continue;
                if (c < 2) l.psReplMode[loc / 16] |= repl[c] << ((loc % 16) * 2);
                else l.interpMode[loc / 16] |= interp[c - 2] << ((loc % 16) * 2);
                loc++;
            }
            continue;
        }
        int k = findOutput(vs, in.slot);
        if (k < 0) {
            return refuse(why, "the fragment stage reads varying slot " + std::to_string(in.slot) + " (" + slotName(in.slot) +
                                   "), which the vertex stage does not write");
        }
        if (!linkAdd(l, in.slot, vs.outputs[k].regid, in.compmask, in.inloc)) {
            return refuse(why, "the link holds " + std::to_string(kMaxStageOutputs) + " entries and the fragment stage reads more varyings than that");
        }
        if (in.flat) {
            for (uint32_t c = 0; c < lastBit(in.compmask); c++) {
                if (((in.compmask >> c) & 1) == 0) continue;
                uint32_t loc = in.inloc + c;
                l.interpMode[loc / 16] |= kInterpFlat << ((loc % 16) * 2);
            }
        }
    }
    if (vs.positionRegid == a6xx::kRegidNone) {
        return refuse(why, std::string(vs.k.name ? vs.k.name : "the vertex stage") + " writes no position: nothing to rasterize");
    }
    if (vs.positionRegid > 0xff) {
        return refuse(why, std::string(vs.k.name ? vs.k.name : "the vertex stage") + " writes its position in a half register: not served");
    }
    uint32_t varyingsOnly[4] = {l.varmask[0], l.varmask[1], l.varmask[2], l.varmask[3]};
    l.positionLoc = l.maxLoc;
    if (!linkAdd(l, kVaryingSlotPos, vs.positionRegid, 0xf, uint8_t(l.maxLoc))) {
        return refuse(why, "the link holds " + std::to_string(kMaxStageOutputs) + " entries and has no room left for the position");
    }
    for (uint32_t i = 0; i < 4; i++) l.varmask[i] = varyingsOnly[i];
    if (vs.pointSizeRegid != a6xx::kRegidNone) {
        l.psizeLoc = l.maxLoc;
        if (!linkAdd(l, kVaryingSlotPsiz, uint8_t(vs.pointSizeRegid), 0x1, uint8_t(l.maxLoc))) {
            return refuse(why, "the link holds " + std::to_string(kMaxStageOutputs) + " entries and has no room left for the point size");
        }
        for (uint32_t i = 0; i < 4; i++) l.varmask[i] = varyingsOnly[i];
    }
    for (uint32_t i = 0; i < fs.numColorOutputs && i < kMaxColorOutputs; i++) {
        if (fs.colorRegid[i] != a6xx::kRegidNone) l.mrtComponents |= 0xfu << (i * 4);
    }
    *out = l;
    return true;
}

}
