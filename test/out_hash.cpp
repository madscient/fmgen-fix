// fmgen の全チップに決まった乱数の書き込みをして、出力をハッシュにする。
// 直したつもりのない所の音が変わっていないかを見る。
//
// 使い方: out_hash                     全部を表示する
//         out_hash --write <ファイル>  基準として書き出す
//         out_hash --check <ファイル>  基準と比べ、変わった区画だけを表示する
//         --fill <0〜255>              確保したメモリを埋める値 (既定は 0)
//
// 終了コードは、--check で変わった区画があれば 1、誤りは 2。
//
// new で確保したメモリは、決まった値で埋めてから使う。値を変えて結果が変わる区画があれば、
// 初期化されないまま使われるメンバがある。

#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <map>
#include <memory>
#include <new>
#include <string>
#include <vector>

#include "console.h"

#include "types.h"
#include "fmgen.h"
#include "opm.h"
#include "opna.h"
#include "opna_ext.h"
#include "opp.h"
#include "opz.h"
#include "psg.h"

static unsigned char gFill = 0;

void* operator new(size_t n)
{
    void* p = malloc(n ? n : 1);
    if (!p)
        throw std::bad_alloc();
    memset(p, gFill, n);
    return p;
}
void* operator new[](size_t n) { return operator new(n); }
void operator delete(void* p) noexcept { free(p); }
void operator delete[](void* p) noexcept { free(p); }
void operator delete(void* p, size_t) noexcept { free(p); }
void operator delete[](void* p, size_t) noexcept { free(p); }

namespace {

class Rng
{
public:
    explicit Rng(uint32_t seed) : m_s(seed) {}
    uint32_t next()
    {
        m_s ^= m_s << 13;
        m_s ^= m_s >> 17;
        m_s ^= m_s << 5;
        return m_s;
    }
    int below(int n) { return int((next() >> 8) % uint32_t(n)); }
private:
    uint32_t m_s;
};

class Device
{
public:
    virtual ~Device() {}
    virtual void write(int addr, int data) = 0;
    virtual void mix(int32_t* buf, int n) = 0;
    virtual void count(int us) = 0;
    virtual void useCount() {}      // タイマーを、合成の中でなく count で進める
};

template<class Chip>
class FmDevice : public Device
{
public:
    template<class Init>
    explicit FmDevice(Init init) : m_mem(1 << 18)
    {
        // ADPCM のメモリ。リズムの WAV は無いので、OPNA のリズムは鳴らない
        Rng r(0x1234567);
        for (uint8& b : m_mem)
            b = uint8(r.next() >> 11);
        init(m_chip, m_mem);
        m_chip.SetTimerInMix(true);
    }
    void useCount() override { m_chip.SetTimerInMix(false); }
    void write(int addr, int data) override { m_chip.SetReg(addr, data); }
    void mix(int32_t* buf, int n) override { m_chip.Mix(buf, n); }
    void count(int us) override { m_chip.Count(us); }
private:
    std::vector<uint8> m_mem;
    Chip m_chip;
};

class PsgDevice : public Device
{
public:
    PsgDevice(int clock, int rate)
    {
        m_psg.SetClock(clock, rate);
        m_psg.Reset();
        m_psg.SetVolume(0);
    }
    void write(int addr, int data) override { m_psg.SetReg(addr, uint8(data)); }
    void mix(int32_t* buf, int n) override
    {
        static_assert(sizeof(PSG::Sample) == sizeof(int32_t), "PSG のサンプルの型");
        m_psg.Mix(reinterpret_cast<PSG::Sample*>(buf), n);
    }
    void count(int) override {}
private:
    PSG m_psg;
};

using MakeDevice = std::function<std::unique_ptr<Device>(int rate)>;
using Write = std::pair<int, int>;
using Generate = std::function<Write(Rng&)>;

struct Section
{
    const char* chip;
    const char* name;
    int nativeRate;
    MakeDevice make;
    std::vector<Write> setup;
    std::vector<Generate> writes;   // 1 回に、この中から 1 つを選んで書く
};

int one(Rng& r, std::initializer_list<int> v) { return *(v.begin() + r.below(int(v.size()))); }

// ---------------------------------------------------------------------------
//  OPM と OPP。testReg はテストレジスタの番地
// ---------------------------------------------------------------------------
template<class Chip>
void addOpm(std::vector<Section>& out, const char* chip, int testReg)
{
    const int clock = 3579545;
    MakeDevice make = [=](int rate) {
        return std::make_unique<FmDevice<Chip>>([&](Chip& c, std::vector<uint8>&) { c.Init(clock, rate); });
    };
    std::vector<Write> setup;
    for (int c = 0; c < 8; c++)
    {
        setup.push_back({ 0x20 + c, 0xc0 | c });
        setup.push_back({ 0x28 + c, 0x30 + c * 5 - (c * 5 % 4 == 3) });
        for (int o = 0; o < 32; o += 8)
        {
            setup.push_back({ 0x40 + c + o, 1 });
            setup.push_back({ 0x60 + c + o, 20 });
            setup.push_back({ 0x80 + c + o, 31 });
            setup.push_back({ 0xe0 + c + o, 0x15 });
        }
        setup.push_back({ 0x08, 0x78 | c });
    }
    const Generate key = [](Rng& r) { return Write(0x08, (r.below(4) ? 0x78 : r.below(16) << 3) | r.below(8)); };
    // DT2 を使わず、音名の在る KC だけ
    const std::vector<Generate> fm = {
        key, key, key,
        [](Rng& r) { return Write(0x20 + r.below(8), 0xc0 | r.below(64)); },
        [](Rng& r) { return Write(0x28 + r.below(8), r.below(8) << 4 | r.below(4) << 2 | r.below(3)); },
        [](Rng& r) { return Write(0x30 + r.below(8), r.below(64) << 2); },
        [](Rng& r) { return Write(0x40 + r.below(32), r.below(128)); },
        [](Rng& r) { return Write(0x60 + r.below(32), r.below(50)); },
        [](Rng& r) { return Write(0x80 + r.below(32), r.below(4) << 6 | (12 + r.below(16))); },
        [](Rng& r) { return Write(0xa0 + r.below(32), 3 + r.below(20)); },
        [](Rng& r) { return Write(0xc0 + r.below(32), 3 + r.below(20)); },
        [](Rng& r) { return Write(0xe0 + r.below(32), r.below(15) << 4 | (1 + r.below(12))); },
    };
    auto with = [&](std::vector<Generate> more) {
        std::vector<Generate> v = fm;
        for (int i = 0; i < 3; i++)
            v.insert(v.end(), more.begin(), more.end());
        return v;
    };
    out.push_back({ chip,  "fm", clock / 64, make, setup, fm });
    out.push_back({ chip,  "eg-edge", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x80 + r.below(32), r.below(4) << 6 | one(r, { 1, 2, 28, 29, 30, 31 })); },
        [](Rng& r) { return Write(0xa0 + r.below(32), one(r, { 1, 2, 28, 29, 30, 31 })); },
        [](Rng& r) { return Write(0xe0 + r.below(32), r.below(16) << 4 | 15); } }) });
    out.push_back({ chip,  "dt2", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0xc0 + r.below(32), r.below(256)); },
        [](Rng& r) { return Write(0x28 + r.below(8), r.below(128)); } }) });
    out.push_back({ chip,  "lfo", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x18, 0xb0 + r.below(80)); },
        [](Rng& r) { return Write(0x19, r.below(256)); },
        [](Rng& r) { return Write(0x1b, r.below(3)); },
        [](Rng& r) { return Write(0x38 + r.below(8), r.below(128)); },
        [](Rng& r) { return Write(0xa0 + r.below(32), 0x80 | (3 + r.below(20))); } }) });
    out.push_back({ chip,  "lfo-noise", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x18, 0xe0 + r.below(32)); },
        [](Rng& r) { return Write(0x19, r.below(256)); },
        [](Rng&) { return Write(0x1b, 3); },
        [](Rng& r) { return Write(0x38 + r.below(8), r.below(128)); } }) });
    out.push_back({ chip,  "noise", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x0f, 0x80 | r.below(32)); } }) });
    for (const char* name : { "csm", "csm-count" })
        out.push_back({ chip,  name, clock / 64, make, setup, with({
            [](Rng& r) { return Write(0x10, 0xc0 + r.below(64)); },
            [](Rng& r) { return Write(0x11, r.below(4)); },
            [](Rng& r) { return Write(0x14, one(r, { 0x81, 0x85, 0x95, 0x01, 0x00 })); } }) });
    out.push_back({ chip,  "test", clock / 64, make, setup, with({
        [=](Rng& r) { return Write(testReg, one(r, { 0, 0, 2, 8 })); },
        [](Rng& r) { return Write(0x19, r.below(256)); },
        [](Rng& r) { return Write(0x38 + r.below(8), r.below(128)); } }) });
    if (std::string(chip) != "OPP")
        return;
    const Generate speed = [](Rng& r) { return Write(r.below(8), one(r, { 0, 1, 3, 16, 255 })); };
    const Generate slow = [](Rng& r) { return Write(0x60 + r.below(32), 0x80 | r.below(60)); };
    out.push_back({ chip, "tl-ramp", clock / 64, make, setup, with({ speed, slow, slow }) });
    out.push_back({ chip, "fill", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x09, one(r, { 0, 0, 0, 0x10 })); }, speed, slow }) });
}

// ---------------------------------------------------------------------------
//  OPZ
// ---------------------------------------------------------------------------
void addOpz(std::vector<Section>& out)
{
    const int clock = 3579545;
    MakeDevice make = [=](int rate) {
        return std::make_unique<FmDevice<FM::OPZ>>([&](FM::OPZ& c, std::vector<uint8>&) { c.Init(clock, rate); });
    };
    std::vector<Write> setup = { { 0x15, 1 }, { 0x0a, 4 } };
    for (int c = 0; c < 8; c++)
    {
        setup.push_back({ 0x20 + c, 0x80 | c });
        setup.push_back({ 0x28 + c, 0x30 + c * 5 });
        setup.push_back({ 0x30 + c, 1 });
        for (int o = 0; o < 32; o += 8)
        {
            setup.push_back({ 0x40 + c + o, 1 });
            setup.push_back({ 0x60 + c + o, 20 });
            setup.push_back({ 0x80 + c + o, 31 });
            setup.push_back({ 0xe0 + c + o, 0x15 });
        }
        setup.push_back({ 0x08, 0x78 | c });
    }
    const Generate key = [](Rng& r) { return Write(0x08, (r.below(4) ? 0x78 : r.below(16) << 3) | r.below(8)); };
    const std::vector<Generate> fm = {
        key, key, key,
        [](Rng& r) { return Write(0x20 + r.below(8), r.below(4) << 6 | r.below(64)); },
        [](Rng& r) { return Write(0x28 + r.below(8), r.below(128)); },
        [](Rng& r) { return Write(0x30 + r.below(8), r.below(64) << 2 | 1); },
        [](Rng& r) { return Write(0x40 + r.below(32), r.below(128)); },
        [](Rng& r) { return Write(0x60 + r.below(32), r.below(50)); },
        [](Rng& r) { return Write(0x80 + r.below(32), r.below(4) << 6 | (12 + r.below(20))); },
        [](Rng& r) { return Write(0xa0 + r.below(32), r.below(24)); },
        [](Rng& r) { return Write(0xc0 + r.below(32), r.below(4) << 6 | r.below(24)); },
        [](Rng& r) { return Write(0xe0 + r.below(32), r.below(256)); },
    };
    auto with = [&](std::vector<Generate> more) {
        std::vector<Generate> v = fm;
        for (int i = 0; i < 3; i++)
            v.insert(v.end(), more.begin(), more.end());
        return v;
    };
    out.push_back({ "OPZ", "fm", clock / 64, make, setup, fm });
    out.push_back({ "OPZ", "wave", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x40 + r.below(32), 0x80 | r.below(128)); },
        [](Rng& r) { return Write(0x80 + r.below(32), r.below(8) << 5 | (12 + r.below(20))); } }) });
    out.push_back({ "OPZ", "reverb", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0xc0 + r.below(32), r.below(4) << 6 | 0x20 | r.below(16)); } }) });
    out.push_back({ "OPZ", "move", clock / 64, make, setup, with({
        [](Rng& r) { return Write(0x30 + r.below(8), r.below(256)); },
        [](Rng& r) { return Write(0x0a, r.below(2) * 4); },
        [](Rng& r) { return Write(0x15, r.below(4) != 0); } }) });
    out.push_back({ "OPZ", "lfo", clock / 64, make, setup, with({
        [](Rng& r) { return Write(r.below(2) ? 0x18 : 0x16, 0xb0 + r.below(80)); },
        [](Rng& r) { return Write(r.below(2) ? 0x19 : 0x17, r.below(256)); },
        [](Rng& r) { return Write(0x1b, r.below(64)); },
        [](Rng& r) { return Write(0x0f, r.below(256)); },
        [](Rng& r) { return Write(0x38 + r.below(8), r.below(256)); },
        [](Rng& r) { return Write(0xa0 + r.below(32), 0x80 | r.below(24)); } }) });
    out.push_back({ "OPZ", "volume", clock / 64, make, setup, with({
        [](Rng& r) { return Write(r.below(2) ? 0x1c : 0x1e, r.below(256)); },
        [](Rng& r) { return Write(0x38 + r.below(8), r.below(2) * 8); },
        [](Rng& r) { return Write(0xa0 + r.below(32), r.below(4) << 5 | r.below(24)); } }) });
    out.push_back({ "OPZ", "tl-ramp", clock / 64, make, setup, with({
        [](Rng& r) { return Write(r.below(8), one(r, { 0, 1, 3, 16, 255 })); },
        [](Rng& r) { return Write(0x60 + r.below(32), 0x80 | r.below(60)); } }) });
}

// ---------------------------------------------------------------------------
//  OPN 系
// ---------------------------------------------------------------------------
void addOpn(std::vector<Section>& out, const char* chip, int clock, int nativeRate, int channels, MakeDevice make)
{
    const int half = channels == 6 ? 2 : 1;
    const bool lfo = channels == 6;
    // オペレータとチャンネルのレジスタの番地。6 音のチップは、後ろの 3 音が 100h から
    auto ch = [=](Rng& r) { return r.below(half) * 0x100 + r.below(3); };
    auto op = [=](Rng& r) { return ch(r) + r.below(4) * 4; };
    auto keyData = [=](Rng& r, int slots) { return slots << 4 | r.below(3) | (half == 2 ? r.below(2) << 2 : 0); };

    std::vector<Write> setup;
    const bool opn2 = std::string(chip).substr(0, 4) == "OPN2";
    if (std::string(chip) != "OPN" && !opn2)
        setup.push_back({ 0x29, 0x80 });
    for (int h = 0; h < half; h++) for (int c = 0; c < 3; c++)
    {
        const int b = h * 0x100 + c;
        setup.push_back({ b + 0xb0, 7 });
        setup.push_back({ b + 0xb4, 0xc0 });
        for (int o = 0; o < 16; o += 4)
        {
            setup.push_back({ b + o + 0x30, 1 });
            setup.push_back({ b + o + 0x40, 20 });
            setup.push_back({ b + o + 0x50, 31 });
            setup.push_back({ b + o + 0x80, 0x15 });
        }
        setup.push_back({ b + 0xa4, 0x22 });
        setup.push_back({ b + 0xa0, 0x69 + c * 20 });
        setup.push_back({ 0x28, 0xf0 | c | h << 2 });
    }
    const Generate key = [=](Rng& r) { return Write(0x28, keyData(r, r.below(4) ? 15 : r.below(16))); };
    const std::vector<Generate> fm = {
        key, key, key,
        [=](Rng& r) { return Write(op(r) + 0x30, r.below(128)); },
        [=](Rng& r) { return Write(op(r) + 0x40, r.below(50)); },
        [=](Rng& r) { return Write(op(r) + 0x50, r.below(4) << 6 | (12 + r.below(16))); },
        [=](Rng& r) { return Write(op(r) + 0x60, 3 + r.below(20)); },
        [=](Rng& r) { return Write(op(r) + 0x70, 3 + r.below(20)); },
        [=](Rng& r) { return Write(op(r) + 0x80, r.below(15) << 4 | (1 + r.below(12))); },
        [=](Rng& r) { return Write(ch(r) + 0xa4, r.below(64)); },
        [=](Rng& r) { return Write(ch(r) + 0xa0, r.below(256)); },
        [=](Rng& r) { return Write(ch(r) + 0xb0, r.below(64)); },
    };
    auto with = [&](std::vector<Generate> more) {
        std::vector<Generate> v = fm;
        for (int i = 0; i < 3; i++)
            v.insert(v.end(), more.begin(), more.end());
        return v;
    };
    out.push_back({ chip, "fm", nativeRate, make, setup, fm });
    out.push_back({ chip, "eg-edge", nativeRate, make, setup, with({
        [=](Rng& r) { return Write(op(r) + 0x50, r.below(4) << 6 | one(r, { 1, 2, 28, 29, 30, 31 })); },
        [=](Rng& r) { return Write(op(r) + 0x60, one(r, { 1, 2, 28, 29, 30, 31 })); },
        [=](Rng& r) { return Write(op(r) + 0x80, r.below(16) << 4 | 15); } }) });
    out.push_back({ chip, "ssg-eg", nativeRate, make, setup, with({
        [=](Rng& r) { return Write(op(r) + 0x90, 8 | r.below(8)); },
        [=](Rng& r) { return Write(op(r) + 0x50, one(r, { 31, 31, 28 })); } }) });
    out.push_back({ chip, "ch3-csm", nativeRate, make, setup, with({
        [](Rng& r) { return Write(0x24, 0xc0 + r.below(64)); },
        [](Rng& r) { return Write(0x25, r.below(4)); },
        [](Rng& r) { return Write(0x27, one(r, { 0x81, 0x95, 0x40, 0x00 })); },
        [](Rng& r) { return Write(0xac + r.below(3), r.below(64)); },
        [](Rng& r) { return Write(0xa8 + r.below(3), r.below(256)); } }) });
    if (std::string(chip) != "OPNB" && std::string(chip) != "OPNBB")
        out.push_back({ chip, "prescaler", nativeRate, make, setup, with({
            [](Rng& r) { return Write(0x2d + r.below(3), 0); } }) });
    if (lfo)
        out.push_back({ chip, "lfo", nativeRate, make, setup, with({
            [](Rng& r) { return Write(0x22, 8 | r.below(8)); },
            [=](Rng& r) { return Write(ch(r) + 0xb4, 0xc0 | r.below(64)); },
            [=](Rng& r) { return Write(op(r) + 0x60, 0x80 | (3 + r.below(20))); } }) });
    if (!opn2)
    {
        std::vector<Generate> ssg = {
            [](Rng& r) { return Write(r.below(6), r.below(256)); },
            [](Rng& r) { return Write(6, r.below(32)); },
            [](Rng& r) { return Write(7, 0xc0 | r.below(64)); },
            [](Rng& r) { return Write(8 + r.below(3), r.below(32)); },
            [](Rng& r) { return Write(11 + r.below(2), r.below(r.below(2) ? 4 : 256)); },
            [](Rng& r) { return Write(13, r.below(16)); },
        };
        out.push_back({ chip, "ssg", nativeRate, make, { { 0, 200 }, { 7, 0xf8 }, { 8, 15 } }, ssg });
    }
    if (std::string(chip) == "OPNA")
        out.push_back({ chip, "adpcm-b", nativeRate, make,
            { { 0x100, 0x20 }, { 0x101, 0xc0 }, { 0x102, 0 }, { 0x103, 0 }, { 0x104, 0xff }, { 0x105, 0x1f },
              { 0x10c, 0xff }, { 0x10d, 0xff }, { 0x109, 0x00 }, { 0x10a, 0x80 }, { 0x10b, 0xff }, { 0x100, 0xb0 } },
            { [](Rng& r) { return Write(0x100, one(r, { 0xa0, 0xb0, 0xb0, 0x60, 0x01 })); },
              [](Rng& r) { return Write(0x101, one(r, { 0xc0, 0x80, 0x40 }) | one(r, { 0, 1, 2 })); },
              [](Rng& r) { return Write(0x102 + r.below(2) * 2, r.below(256)); },
              [](Rng& r) { return Write(0x103, r.below(4)); },
              [](Rng& r) { return Write(0x105, 8 + r.below(8)); },
              [](Rng& r) { return Write(0x108, r.below(256)); },
              [](Rng& r) { return Write(0x10a, 0x20 + r.below(200)); },
              [](Rng& r) { return Write(0x10b, 100 + r.below(156)); } } });
    if (std::string(chip) == "OPNB" || std::string(chip) == "OPNBB")
    {
        std::vector<Write> a = { { 0x101, 0x3f } };
        for (int i = 0; i < 6; i++)
        {
            a.push_back({ 0x108 + i, 0xdf });
            a.push_back({ 0x110 + i, i * 16 });
            a.push_back({ 0x118 + i, 0 });
            a.push_back({ 0x120 + i, i * 16 + 15 });
            a.push_back({ 0x128 + i, 0 });
        }
        a.push_back({ 0x100, 0x3f });
        out.push_back({ chip, "adpcm-a", nativeRate, make, a,
            { [](Rng& r) { return Write(0x100, r.below(64)); },
              [](Rng& r) { return Write(0x100, 0x80 | r.below(64)); },
              [](Rng& r) { return Write(0x101, 32 + r.below(32)); },
              [](Rng& r) { return Write(0x108 + r.below(6), 0xc0 | r.below(32)); },
              [](Rng& r) { return Write(0x110 + r.below(6), r.below(200)); },
              [](Rng& r) { return Write(0x120 + r.below(6), 200 + r.below(56)); } } });
        out.push_back({ chip, "adpcm-b", nativeRate, make,
            { { 0x11, 0xc0 }, { 0x12, 0 }, { 0x13, 0 }, { 0x14, 0xff }, { 0x15, 0 }, { 0x19, 0 }, { 0x1a, 0x80 },
              { 0x1b, 0xff }, { 0x10, 0x90 } },
            { [](Rng& r) { return Write(0x10, one(r, { 0x80, 0x90, 0x90, 0x01 })); },
              [](Rng& r) { return Write(0x11, one(r, { 0xc0, 0x80, 0x40 })); },
              [](Rng& r) { return Write(0x12, r.below(128)); },
              [](Rng& r) { return Write(0x14, 128 + r.below(128)); },
              [](Rng& r) { return Write(0x1a, 0x20 + r.below(200)); },
              [](Rng& r) { return Write(0x1b, 100 + r.below(156)); } } });
    }
    if (opn2)
        out.push_back({ chip, "dac", nativeRate, make, setup, with({
            [](Rng& r) { return Write(0x2a, r.below(256)); },
            [](Rng& r) { return Write(0x2a, r.below(256)); },
            [](Rng& r) { return Write(0x2b, one(r, { 0x80, 0x80, 0 })); } }) });
}

std::vector<Section> sections()
{
    std::vector<Section> v;
    addOpm<FM::OPM>(v, "OPM", 0x01);
    addOpm<FM::OPP>(v, "OPP", 0x09);
    addOpz(v);
    addOpn(v, "OPN", 3993600, 3993600 / 72, 3, [](int rate) {
        return std::make_unique<FmDevice<FM::OPN>>([&](FM::OPN& c, std::vector<uint8>&) { c.Init(3993600, rate); });
    });
    addOpn(v, "OPNA", 7987200, 7987200 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPNA>>([&](FM::OPNA& c, std::vector<uint8>& m) {
            // リズムの WAV を、たまたま実行した場所から読まないように、無い場所を渡す
            c.Init(7987200, rate, false, "?/");
            memcpy(c.GetADPCMBuffer(), m.data(), 0x40000);
        });
    });
    addOpn(v, "OPNB", 8000000, 8000000 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPNB>>([&](FM::OPNB& c, std::vector<uint8>& m) {
            c.Init(8000000, rate, false, m.data(), int(m.size()), m.data(), int(m.size()));
        });
    });
    addOpn(v, "OPNBB", 8000000, 8000000 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPNBB>>([&](FM::OPNBB& c, std::vector<uint8>& m) {
            c.Init(8000000, rate, false, m.data(), int(m.size()), m.data(), int(m.size()));
        });
    });
    addOpn(v, "OPN2", 7670453, 7670453 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPN2>>([&](FM::OPN2& c, std::vector<uint8>&) { c.Init(7670453, rate); });
    });
    addOpn(v, "OPN3L", 8000000, 8000000 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPN3L>>([&](FM::OPN3L& c, std::vector<uint8>&) { c.Init(8000000, rate); });
    });
    addOpn(v, "OPN2L", 7670453, 7670453 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPN2L>>([&](FM::OPN2L& c, std::vector<uint8>&) { c.Init(7670453, rate); });
    });
    addOpn(v, "OPN2C", 7670453, 7670453 / 144, 6, [](int rate) {
        return std::make_unique<FmDevice<FM::OPN2C>>([&](FM::OPN2C& c, std::vector<uint8>&) { c.Init(7670453, rate); });
    });
    MakeDevice psg = [](int rate) { return std::make_unique<PsgDevice>(3579545, rate); };
    v.push_back({ "SSG", "tone", 3579545 / 16, psg, { { 0, 200 }, { 7, 0xf8 }, { 8, 15 }, { 9, 12 } },
        { [](Rng& r) { return Write(r.below(6), r.below(256)); },
          [](Rng& r) { return Write(7, 0xf8 | r.below(7)); },
          [](Rng& r) { return Write(8 + r.below(3), r.below(16)); } } });
    v.push_back({ "SSG", "noise-env", 3579545 / 16, psg, { { 0, 200 }, { 7, 0xc0 }, { 8, 15 }, { 9, 16 }, { 11, 40 }, { 13, 14 } },
        { [](Rng& r) { return Write(6, r.below(32)); },
          [](Rng& r) { return Write(7, 0xc0 | r.below(63)); },
          [](Rng& r) { return Write(8 + r.below(3), r.below(32)); },
          [](Rng& r) { return Write(11, r.below(256)); },
          [](Rng& r) { return Write(12, r.below(4)); },
          [](Rng& r) { return Write(13, r.below(16)); } } });
    return v;
}

struct Result
{
    uint64_t hash;
    double rmsDb;       // 1 を 0 dB とした大きさ。無音は -inf
};

Result render(const Section& s, int rate)
{
    std::unique_ptr<Device> d = s.make(rate);
    if (std::string(s.name) == "csm-count")
        d->useCount();
    for (const Write& w : s.setup)
        d->write(w.first, w.second);
    uint64_t h = 1469598103934665603ull;
    double e = 0;
    int64_t total = 0;
    int us = 0;
    std::vector<int32_t> buf;
    for (uint32_t seed = 1; seed <= 4; seed++)
    {
        Rng r(seed * 0x9e3779b9u);
        for (int step = 0; step < 1500; step++)
        {
            for (int i = r.below(4); i > 0; i--)
            {
                const Write w = s.writes[r.below(int(s.writes.size()))](r);
                d->write(w.first, w.second);
            }
            const int n = 1 + r.below(48);
            buf.assign(n * 2, 0);
            d->mix(buf.data(), n);
            us += n * 1000000 / rate;
            if (us >= 100)
            {
                d->count(us);
                us = 0;
            }
            for (int32_t v : buf)
            {
                for (int b = 0; b < 32; b += 8)
                    h = (h ^ uint8_t(uint32_t(v) >> b)) * 1099511628211ull;
                e += double(v) * v;
            }
            total += n * 2;
        }
    }
    return { h, 10 * std::log10(e / double(total)) };
}

int usage()
{
    fprintf(stderr, "usage: out_hash [--write <file> | --check <file>] [--fill <0-255>]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    Console console;
    std::string mode, path;
    for (int i = 1; i < argc; i++)
    {
        const std::string a = argv[i];
        if ((a == "--write" || a == "--check") && i + 1 < argc)
            mode = a, path = argv[++i];
        else if (a == "--fill" && i + 1 < argc)
            gFill = static_cast<unsigned char>(atoi(argv[++i]));
        else
            return usage();
    }

    std::map<std::string, std::string> base;
    if (mode == "--check")
    {
        FILE* f = fopen(path.c_str(), "r");
        if (!f)
        {
            fprintf(stderr, "開けない: %s\n", path.c_str());
            return 2;
        }
        char key[64], hash[32];
        while (fscanf(f, "%63s %31s %*[^\n]", key, hash) == 2)
            base[key] = hash;
        fclose(f);
    }
    FILE* out = stdout;
    if (mode == "--write" && !(out = fopen(path.c_str(), "wb")))
    {
        fprintf(stderr, "書けない: %s\n", path.c_str());
        return 2;
    }

    int n = 0, changed = 0, silent = 0;
    for (const Section& s : sections())
    {
        for (int rate : { s.nativeRate, 48000, 44100 })
        {
            const Result r = render(s, rate);
            char key[64], hash[32];
            snprintf(key, sizeof(key), "%s/%s/%s", s.chip, s.name, rate == s.nativeRate ? "native" : rate == 48000 ? "48000" : "44100");
            snprintf(hash, sizeof(hash), "%016llx", static_cast<unsigned long long>(r.hash));
            n++;
            if (!(r.rmsDb > 0))
            {
                fprintf(stderr, "無音: %s\n", key);
                silent++;
            }
            if (mode != "--check")
                fprintf(out, "%s %s %.1f\n", key, hash, r.rmsDb);
            else if (!base.count(key) || base[key] != hash)
            {
                printf("変わった: %s (%.1f dB)\n", key, r.rmsDb);
                changed++;
            }
        }
    }
    if (out != stdout)
        fclose(out);
    if (mode == "--check")
        printf("%d 区画のうち、変わった区画 %d\n", n, changed);
    else
        fprintf(stderr, "%d 区画\n", n);
    return silent ? 2 : changed ? 1 : 0;
}
