// lit.cpp - see c5r/globe/lit.h
// SPDX-License-Identifier: GPL-3.0-or-later
#include "c5r/globe/lit.h"

#include <algorithm>
#include <cstring>
#include <string>

#include "c5r/shaders/dxbc.h"

namespace c5r {
namespace globe {
namespace {

thread_local std::vector<LightConstant> t_rows;

// opcodes and operand types of shader model 5 bytecode (d3d11TokenizedProgramFormat.hpp)
const uint32_t OP_DP2 = 15, OP_MOV = 54, OP_CUSTOM = 53, OP_DCL_FIRST = 88, OP_DCL_LAST = 106, OP_DCL_INPUT_PS = 98, OP_DCL_TEMPS = 104,
               OP_DCL5_FIRST = 143, OP_DCL5_LAST = 162;
const uint32_t TYPE_TEMP = 0, TYPE_INPUT = 1, TYPE_IMM32 = 4, TYPE_IMM64 = 5, TYPE_CB = 8;

uint32_t rd(const uint8_t* p) {
    uint32_t v;
    std::memcpy(&v, p, 4);
    return v;
}

struct Rewriter {
    const std::vector<LightConstant>& rows;
    uint32_t temps = 0;
    std::vector<uint32_t> out;
    std::vector<bool> used;

    int find(uint32_t slot, uint32_t row) const {
        for (size_t i = 0; i < rows.size(); ++i)
            if (rows[i].slot == slot && rows[i].row == row) return static_cast<int>(i);
        return -1;
    }

    // copies one operand from t[at], end exclusive; false when it does not fit
    bool operand(const std::vector<uint32_t>& t, size_t& at, size_t end) {
        if (at >= end) return false;
        const uint32_t k = t[at++];
        const size_t head = out.size();
        out.push_back(k);
        for (uint32_t x = k; x >> 31;) {
            if (at >= end) return false;
            x = t[at++];
            out.push_back(x);
        }
        const uint32_t type = k >> 12 & 0xff, dims = k >> 20 & 3, comps = k & 3;
        if (type == TYPE_IMM32 || type == TYPE_IMM64) {
            const size_t n = (comps == 2 ? 4u : comps == 1 ? 1u : 0u) * (type == TYPE_IMM64 ? 2u : 1u);
            if (at + n > end) return false;
            out.insert(out.end(), t.begin() + static_cast<long>(at), t.begin() + static_cast<long>(at + n));
            at += n;
            return true;
        }
        if (type == TYPE_CB && dims == 2 && (k >> 22 & 7) == 0 && (k >> 25 & 7) == 0) {
            if (at + 2 > end) return false;
            const int i = find(t[at], t[at + 1]);
            if (i >= 0) {
                used[static_cast<size_t>(i)] = true;
                out[head] = (k & ~(0xffu << 12 | 3u << 20 | 7u << 22 | 7u << 25)) | TYPE_TEMP << 12 | 1u << 20;
                out.push_back(temps + static_cast<uint32_t>(i));
            } else {
                out.push_back(t[at]);
                out.push_back(t[at + 1]);
            }
            at += 2;
            return true;
        }
        for (uint32_t d = 0; d < dims; ++d) {
            const uint32_t rep = k >> (22 + 3 * d) & 7;   // 0 number, 1 two numbers, 2 operand, 3 number + operand
            const size_t n = rep == 0 || rep == 3 ? 1 : rep == 1 || rep == 4 ? 2 : 0;
            if (at + n > end) return false;
            for (size_t i = 0; i < n; ++i) out.push_back(t[at++]);
            if (rep >= 2 && !operand(t, at, end)) return false;
        }
        return true;
    }
};

bool isDeclaration(uint32_t op) { return (op >= OP_DCL_FIRST && op <= OP_DCL_LAST) || (op >= OP_DCL5_FIRST && op <= OP_DCL5_LAST); }

void put(std::vector<uint8_t>& o, uint32_t v) {
    const uint8_t* p = reinterpret_cast<const uint8_t*>(&v);
    o.insert(o.end(), p, p + 4);
}

}  // namespace

LightScope::LightScope(const LightConstant* c, size_t n) { t_rows.assign(c, c + n); }
LightScope::~LightScope() { t_rows.clear(); }
const std::vector<LightConstant>& lightConstants() { return t_rows; }

Status relight(const uint8_t* code, size_t size, const std::vector<LightConstant>& rows, std::vector<uint8_t>& result, uint32_t& reg) {
    shaders::DxbcContainer c;
    C5R_TRY(shaders::parseDxbc(code, size, c));
    const shaders::DxbcChunk* prog = c.program();
    const shaders::DxbcChunk* sig = c.find(shaders::fourcc('I', 'S', 'G', 'N'));
    if (!prog || !sig || c.stage != shaders::Stage::Pixel || c.major != 5 || sig->size < 8) return Status::fail(Err::BadLayout, "relight: not a ps_5_0 with ISGN");

    // the inputs: 24 bytes each (name, index, system value, type, register, masks), then the names
    const uint32_t count = rd(sig->data);
    if (sig->size < 8 + 24 * static_cast<size_t>(count)) return Status::fail(Err::BadLayout, "relight: ISGN too short");
    reg = 0;
    for (uint32_t i = 0; i < count; ++i) reg = std::max(reg, rd(sig->data + 8 + 24 * i + 16) + 1);

    std::vector<uint32_t> t(prog->size / 4);
    std::memcpy(t.data(), prog->data, t.size() * 4);
    if (t.size() < 2 || t[1] > t.size()) return Status::fail(Err::BadLayout, "relight: program length");
    t.resize(t[1]);

    Rewriter w{rows, 0, {}, {}};
    w.used.assign(rows.size(), false);
    std::vector<uint32_t> head(t.begin(), t.begin() + 2), body;
    size_t at = 2;
    bool begun = false;
    size_t tempsAt = 0;
    while (at < t.size()) {
        const uint32_t op = t[at] & 0x7ff;
        const size_t n = op == OP_CUSTOM ? (at + 1 < t.size() ? t[at + 1] : 0) : t[at] >> 24 & 0x7f;
        if (n == 0 || at + n > t.size()) return Status::fail(Err::BadLayout, "relight: instruction length");
        if (!begun && (isDeclaration(op) || op == OP_CUSTOM)) {
            if (op == OP_DCL_TEMPS) {
                w.temps = t[at + 1];
                tempsAt = head.size() + 1;
            }
            head.insert(head.end(), t.begin() + static_cast<long>(at), t.begin() + static_cast<long>(at + n));
            at += n;
            continue;
        }
        begun = true;
        if (op == OP_CUSTOM) {
            body.insert(body.end(), t.begin() + static_cast<long>(at), t.begin() + static_cast<long>(at + n));
            at += n;
            continue;
        }
        w.out.clear();
        size_t p = at;
        uint32_t x = t[p];
        w.out.push_back(t[p++]);
        while (x >> 31) {
            if (p >= at + n) return Status::fail(Err::BadLayout, "relight: extended opcode");
            x = t[p];
            w.out.push_back(t[p++]);
        }
        while (p < at + n)
            if (!w.operand(t, p, at + n)) return Status::fail(Err::BadLayout, "relight: operand of opcode " + std::to_string(op));
        w.out[0] = (w.out[0] & ~(0x7fu << 24)) | static_cast<uint32_t>(w.out.size()) << 24;
        body.insert(body.end(), w.out.begin(), w.out.end());
        at += n;
    }
    bool any = false;
    for (bool u : w.used) any = any || u;
    if (!any) return Status::fail(Err::NotFound, "relight: none of the rows is read");
    if (!tempsAt) return Status::fail(Err::BadLayout, "relight: no temps");

    // the new inputs and what the rows become
    std::vector<uint32_t> pre;
    auto ins = [&](std::initializer_list<uint32_t> v) {
        std::vector<uint32_t> i(v);
        i[0] |= static_cast<uint32_t>(i.size()) << 24;
        pre.insert(pre.end(), i.begin(), i.end());
    };
    const uint32_t temp = 1u << 20 | TYPE_TEMP << 12 | 2, input = 1u << 20 | TYPE_INPUT << 12 | 2, cb = 2u << 20 | TYPE_CB << 12 | 2;
    auto mask = [](uint32_t m) { return m << 4; };
    auto swz = [](uint32_t x, uint32_t y, uint32_t z, uint32_t u) { return 1u << 2 | (x | y << 2 | z << 4 | u << 6) << 4; };
    ins({OP_DCL_INPUT_PS | 2u << 11, input | mask(15), reg});       // linear
    ins({OP_DCL_INPUT_PS | 2u << 11, input | mask(7), reg + 1});
    for (size_t i = 0; i < rows.size(); ++i) {
        if (!w.used[i]) continue;
        const uint32_t r = w.temps + static_cast<uint32_t>(i), s = rows[i].slot, k = rows[i].row;
        ins({OP_MOV, temp | mask(15), r, cb | swz(0, 1, 2, 3), s, k});
        if (rows[i].place)
            ins({OP_MOV, temp | mask(7), r, input | swz(0, 1, 2, 2), reg + 1});
        else {
            ins({OP_DP2, temp | mask(1), r, cb | swz(0, 1, 0, 0), s, k, input | swz(0, 1, 0, 0), reg});
            ins({OP_DP2, temp | mask(2), r, cb | swz(0, 1, 0, 0), s, k, input | swz(2, 3, 2, 2), reg});
        }
    }
    head[tempsAt] = w.temps + static_cast<uint32_t>(rows.size());
    std::vector<uint32_t> prg = head;
    prg.insert(prg.end(), pre.begin(), pre.end());
    prg.insert(prg.end(), body.begin(), body.end());
    prg[1] = static_cast<uint32_t>(prg.size());

    std::vector<uint8_t> in;
    put(in, count + 2);
    put(in, rd(sig->data + 4));
    const uint32_t moved = 48;
    for (uint32_t i = 0; i < count; ++i)
        for (uint32_t j = 0; j < 6; ++j) put(in, rd(sig->data + 8 + 24 * i + 4 * j) + (j == 0 ? moved : 0));
    const uint32_t names = sig->size + moved;
    const uint32_t extra[2][6] = {{names, 0, 0, 3, reg, 0x0f0f}, {names + 10, 0, 0, 3, reg + 1, 0x0707}};
    for (const auto& e : extra)
        for (uint32_t v : e) put(in, v);
    in.insert(in.end(), sig->data + 8 + 24 * count, sig->data + sig->size);
    const char text[] = "GLOBETURN\0GLOBEEYE";
    in.insert(in.end(), text, text + sizeof text);
    while (in.size() % 4) in.push_back(0);

    // the container again
    result.assign(code, code + 28);
    put(result, static_cast<uint32_t>(c.chunks.size()));
    result.resize(32 + 4 * c.chunks.size());
    for (size_t i = 0; i < c.chunks.size(); ++i) {
        const shaders::DxbcChunk& k = c.chunks[i];
        const uint32_t off = static_cast<uint32_t>(result.size());
        std::memcpy(&result[32 + 4 * i], &off, 4);
        const uint8_t* d = k.data;
        size_t n = k.size;
        if (&k == sig) {
            d = in.data();
            n = in.size();
        } else if (&k == prog) {
            d = reinterpret_cast<const uint8_t*>(prg.data());
            n = prg.size() * 4;
        }
        put(result, k.fourcc);
        put(result, static_cast<uint32_t>(n));
        result.insert(result.end(), d, d + n);
    }
    const uint32_t total = static_cast<uint32_t>(result.size());
    std::memcpy(&result[24], &total, 4);
    shaders::dxbcFixChecksum(result.data(), result.size());
    return Status::Ok();
}

}  // namespace globe
}  // namespace c5r
