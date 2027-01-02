// fmgen の OPN 系の FM を、Nuked-OPN2 と Nuked-OPNB に 1 サンプルずつ比べる。
//
//   opn_cmp <OPN|OPNA|OPNB|OPNBB|OPN3L|OPN2|OPN2C|OPN2L> [--only <組>] [-v]
//
// 両方に同じ書き込みをし、オペレータの 14 ビットの出力と、左右の出力を全部比べる。
// OPN2・OPN2C・OPN2L の相手は Nuked-OPN2、ほかの 5 つの相手は Nuked-OPNB。YM2608 と YM2203 の FM は、YM2610B と同じ計算をする
// ものとして比べる。YM2612 の DAC の段差は、実チップで測った大きさを、相手の YM3438 の出力に足して比べる。
// YMF276 の模型は無いので、左右の出力は、相手の 24 個のオペレータの出力から、チャンネルごとに 14 ビットで頭打ちにして作る。OPN では前の 3 チャンネルだけを見て、出力は DAC の形を別に計算して比べる。
// 違いが無ければ終了コード 0、あれば 1、使い方の誤りは 2。
//
// 内部の値を読むため、private と protected を public に置き換えてビルドする (CMakeLists.txt)。
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "console.h"

#include "types.h"
#include "fmgen.h"
#include "opna.h"
#include "opna_ext.h"

extern "C" {
#include NUKED_OPN2_H
#include NUKED_OPNB_H
}

namespace {

// 番地とデータの組。番地が wait なら、データの数だけサンプルを進める。100h からは後ろの 3 チャンネル
using Writes = std::vector<std::pair<int, int>>;
constexpr int wait = -1;
constexpr int WRITE_SAMPLES = 4;        // 1 件の書き込みにかけるサンプルの数
constexpr int PRE_SAMPLES = 3000;       // 曲の前に空回しする数
constexpr int PRE_LEAD = 4;             // そのうち fmgen が少なく回す数。EG の時計が揃う
constexpr int OP_LEAD = 2;              // オペレータの出力が、相手より早いサンプルの数

enum class ChipType { OPN, OPNA, OPNB, OPNBB, OPN3L, OPN2, OPN2C, OPN2L };
const char* const kNames[] = { "OPN", "OPNA", "OPNB", "OPNBB", "OPN3L", "OPN2", "OPN2C", "OPN2L" };
ChipType gChip = ChipType::OPN2;
bool opn2() { return gChip >= ChipType::OPN2; }
constexpr int DAC_STEP = 7;             // YM2612 の DAC が 0 をまたぐ所で余分に跳ぶ段の数。実チップの値
bool gVerbose = false;
int gItems = 0, gNg = 0;

int channels() { return gChip == ChipType::OPN ? 3 : 6; }

// オペレータは S1・S2・S3・S4 の順に、それぞれチャンネル 1 から
struct Trace
{
    std::vector<int> op[24], left, right;
};

// 書いた値が効き始めるサンプルは、チップではレジスタごとに違い、同じサンプルの中でもスロットごとに違う。
// fmgen はどれも、書いた次の出力から効く。相手には 24 個のスロットが揃う所 (cycle、1 サンプルは 24) で書き、
// fmgen には、そのレジスタが効くサンプル (when) の手前で書く。1 つのレジスタの中でも、値によって効く所が
// 違うものがある。番地に次の印を付けて、変わる値ごとに分けて書く
constexpr int EARLY = 0x1000;           // 60h の AMON、90h の反転、B0h のフィードバック
constexpr int PAN = 0x2000;             // B4h の左右

struct Timing { int cycle, when; };
Timing timing(int addr)
{
    const int kind = addr & 0xf0;
    if (addr & PAN)
        return opn2() ? Timing{ 28, 0 } : Timing{ 23, 1 };
    if (addr & EARLY)
        return { 11, 1 };
    if (addr == 0x2a || addr == 0x2b)
        return { 36, 0 };
    if (addr == 0x21)
        return { 28, 1 };
    if (kind == 0x20)
        return { 23, addr == 0x22 ? 1 : 2 };
    if (kind >= 0xa0)
        return { 17, 1 };
    return { 11, kind >= 0x50 ? 2 : 1 };
}

// ---------------------------------------------------------------------------
//  相手
// ---------------------------------------------------------------------------
class Ref
{
public:
    virtual ~Ref() {}
    virtual void bus(int port, int data) = 0;
    virtual void clock(int cycle) = 0;      // 1 サンプルの 24 分の 1 進める
    virtual int op(int slot) const = 0;     // slot は S1・S3・S2・S4 の順 (チップの中の順)
    virtual int inc(int slot) const = 0;    // 位相の増分。2^20 で 1 周
    virtual int scale() const = 0;          // fmgen の出力は、チップが捨てた桁の分だけ大きい
    virtual int lead() const = 0;           // fmgen の左右の出力が、早いサンプルの数
    int left = 0, right = 0;

    void step(Trace* t, int when = -1, int port = -1, int data = 0)
    {
        for (int i = 0; i < 24; i++)
        {
            if (i == when)
                bus(port, data);
            clock(i);
            // 出力の計算は、スロットの番号の 5 つ後。ここで 1 サンプル分が揃う
            static const int order[4] = { 0, 2, 1, 3 };
            for (int k = 0; t && i == 4 && k < 24; k++)
                t->op[k].push_back(op(order[k / 6] * 6 + k % 6));
        }
        if (!t)
            return;
        t->left.push_back(left);
        t->right.push_back(right);
    }
    void write(int addr, int data, Trace* t)
    {
        const int part = addr >> 8 & 1, cycle = timing(addr).cycle;
        step(t, 0, part * 2, addr & 0xff);
        for (int i = 1; i < WRITE_SAMPLES; i++)
            step(t, cycle - (i - 1) * 24, part * 2 + 1, data);
    }
};

class Opn2Ref : public Ref
{
public:
    Opn2Ref() { OPN2_SetChipType(ym3438_mode_readmode); OPN2_Reset(&c); }
    void bus(int port, int data) override { OPN2_Write(&c, port, uint8_t(data)); }
    void clock(int cycle) override
    {
        // 6 チャンネルが 4 周期ずつ、順に出る。同じサンプルの 6 つが揃うのは、後ろの半分から次の前の半分まで
        Bit16s b[2];
        const int v = cycle / 4 == 1 && c.dacen ? (c.dacdata & 0x1ff ^ 0x100) - 0x100 : c.ch_lock;
        OPN2_Clock(&c, b);
        if (cycle % 4 == 3)
        {
            l += b[0], r += b[1];
            // 段差は、左右のどちらに出すかによらず、チャンネルの値の符号だけで決まる
            if (gChip == ChipType::OPN2 && v < 0)
                l -= DAC_STEP, r -= DAC_STEP;
            if ((b[0] && b[0] != v) || (b[1] && b[1] != v))
                printf("NG 相手のチャンネルの値を読み違えている (%d、%d / %d)\n", v, b[0], b[1]), exit(2);
        }
        if (cycle == 11)
            left = l, right = r, l = r = 0;
    }
    int op(int slot) const override { return c.fm_out[slot]; }
    int inc(int slot) const override { return c.pg_inc[slot]; }
    int scale() const override { return 32; }
    int lead() const override { return 3; }
private:
    ym3438_t c;
    int l = 0, r = 0;
};

class OpnbRef : public Ref
{
public:
    OpnbRef()
    {
        OPNB_Reset(&c, gChip == ChipType::OPNB ? opnb_type_ym2610 : opnb_type_ym2610b, nullptr, nullptr);
        while (c.cycles)
            clock(0);
    }
    void bus(int port, int data) override { OPNB_Write(&c, port, uint8_t(data)); }
    void clock(int) override
    {
        int32_t b[3];
        OPNB_Clock(&c, b);
        left = b[0]; right = b[1];
    }
    int op(int slot) const override { return c.fm_out[slot]; }
    int inc(int slot) const override { return c.pg_inc[slot]; }
    int scale() const override { return 2; }
    int lead() const override { return 1; }
private:
    opnb_t c;
};

std::unique_ptr<Ref> makeRef(bool opnb = false)
{
    if (opn2() && !opnb)
        return std::make_unique<Opn2Ref>();
    return std::make_unique<OpnbRef>();
}

// ---------------------------------------------------------------------------
//  fmgen
// ---------------------------------------------------------------------------
class Dut
{
public:
    virtual ~Dut() {}
    virtual void write(int addr, int data) = 0;
    virtual FM::Operator& op(int i) = 0;
    virtual void mix(FM::Sample* b, int n) = 0;
    void step(Trace* t)
    {
        FM::Sample b[2] = { 0, 0 };
        mix(b, 1);
        if (!t)
            return;
        for (int i = 0; i < 24; i++)
            t->op[i].push_back(i % 6 < channels() ? op(i).Out() : 0);
        t->left.push_back(b[0]);
        t->right.push_back(b[1]);
    }
};

template<class Chip>
class FmgenDut : public Dut
{
public:
    template<class Init> explicit FmgenDut(Init init)
    {
        init(m);
        m.SetTimerInMix(true);
        // LFO の数え始めは、EG の時計の合わせ方では揃わない
        m.lfo.count_ = opn2() ? 5 : 6;
    }
    void write(int addr, int data) override { m.SetReg(addr, data); }
    FM::Operator& op(int i) override { return m.ch[i % 6].op[i / 6]; }
    void mix(FM::Sample* b, int n) override { m.Mix(b, n); }
private:
    Chip m;
};

std::unique_ptr<Dut> makeDut()
{
    static constexpr int CLOCK = 144 * 48000;
    switch (gChip)
    {
    case ChipType::OPN:
        return std::make_unique<FmgenDut<FM::OPN>>([](FM::OPN& c) { c.Init(CLOCK / 2, 48000); });
    case ChipType::OPNA:
        return std::make_unique<FmgenDut<FM::OPNA>>([](FM::OPNA& c) { c.Init(CLOCK, 48000, false, "?/"); c.SetReg(0x29, 0x80); });
    case ChipType::OPNB:
        return std::make_unique<FmgenDut<FM::OPNB>>([](FM::OPNB& c) { c.Init(CLOCK, 48000); });
    case ChipType::OPNBB:
        return std::make_unique<FmgenDut<FM::OPNBB>>([](FM::OPNBB& c) { c.Init(CLOCK, 48000); });
    case ChipType::OPN3L:
        return std::make_unique<FmgenDut<FM::OPN3L>>([](FM::OPN3L& c) { c.Init(CLOCK, 48000, false, "?/"); c.SetReg(0x29, 0x80); });
    case ChipType::OPN2:
        return std::make_unique<FmgenDut<FM::OPN2>>([](FM::OPN2& c) { c.Init(CLOCK, 48000); });
    case ChipType::OPN2C:
        return std::make_unique<FmgenDut<FM::OPN2C>>([](FM::OPN2C& c) { c.Init(CLOCK, 48000); });
    case ChipType::OPN2L:
        return std::make_unique<FmgenDut<FM::OPN2L>>([](FM::OPN2L& c) { c.Init(CLOCK, 48000); });
    }
    return nullptr;
}

// ---------------------------------------------------------------------------
//  比べ
// ---------------------------------------------------------------------------
struct Result
{
    long bad = 0, total = 0;        // オペレータの出力の、食い違うサンプル
    long out = 0;                   // 左右の出力の、食い違うサンプル
    double error = 0, signal = 0;   // オペレータの出力の、差と音の二乗の和
    double loud = 0;                // 左右の出力の二乗の和
    int first = -1, where = -1;

    void add(const Result& r)
    {
        bad += r.bad; total += r.total; out += r.out; error += r.error; signal += r.signal; loud += r.loud;
    }
    double db() const { return error > 0 ? 10 * std::log10(error / std::max(signal, 1.)) : -200; }
};

// YM3014・YM3016 に送れる値。10 ビットに収まるまで桁を捨てる
int dac10(int v)
{
    v = std::min(std::max(v, -32768), 32767);
    int step = 1;
    while (std::floor(double(v) / step) > 511 || std::floor(double(v) / step) < -512)
        step *= 2;
    return int(std::floor(double(v) / step)) * step;
}

// 同じ書き込みをして、最初の鍵から後ろを比べる。
// carriers は、OPN と OPN2L の出力を計算するときに足すオペレータ (ビット 0 から S1・S2・S3・S4)。0 なら出力は見ない
Result compare(const Writes& w, int samples, int carriers = 0, bool opnb = false)
{
    Trace r, d;
    size_t start = 0;
    auto ref = makeRef(opnb);
    auto dut = makeDut();
    for (int i = 0; i < PRE_SAMPLES; i++) ref->step(nullptr);
    for (int i = 0; i < PRE_SAMPLES - PRE_LEAD; i++) dut->step(nullptr);
    for (const auto& x : w)
    {
        if (x.first == wait)
        {
            for (int i = 0; i < x.second; i++) ref->step(&r), dut->step(&d);
            continue;
        }
        if (x.first == 0x28 && (x.second & 0xf0) && !start)
            start = r.left.size();
        ref->write(x.first, x.second, &r);
        for (int i = 0; i < WRITE_SAMPLES; i++)
        {
            if (i == timing(x.first).when)
                dut->write(x.first & 0x1ff, x.second);
            dut->step(&d);
        }
    }
    for (int i = 0; i < samples; i++) ref->step(&r), dut->step(&d);

    Result x;
    const size_t end = r.left.size();
    start = std::max<size_t>(start, 4);
    for (int i = 0; i < 24; i++)
    {
        if (i % 6 >= channels())
            continue;
        for (size_t t = start; t < end; t++)
        {
            const double a = d.op[i][t - OP_LEAD], b = r.op[i][t];
            x.total++;
            x.signal += b * b;
            if (a == b)
                continue;
            x.error += (a - b) * (a - b);
            if (!x.bad++ || int(t - start) < x.first)
                x.first = int(t - start), x.where = i;
        }
    }
    // OPN2L の左右は、曲の頭で決めたまま変えない組でだけ見る
    int pan[6] = { 3, 3, 3, 3, 3, 3 };
    for (const auto& x : w)
        if (x.first >= 0 && (x.first & 0xfc) == 0xb4)
            pan[(x.first >> 8 & 1) * 3 + (x.first & 3)] = x.second >> 6;
    for (size_t t = start; t < end; t++)
    {
        int l = 0, rt = 0, lead = ref->lead();
        if (gChip == ChipType::OPN)
        {
            // 和の区切りは、チャンネル 3 の S3 の手前。そこから後ろのスロットは、次のサンプルに入る (実チップの録音で確かめた)
            for (int i = 0; i < 24; i++)
            {
                const int s = i / 6, c = i % 6;
                const bool now = s == 0 || (s == 2 && c < 2);
                l += c < 3 && carriers >> s & 1 ? r.op[i][now ? t : t - 1] : 0;
            }
            l = rt = dac10(l);
            lead = OP_LEAD;
        }
        else if (gChip == ChipType::OPN2L)
        {
            for (int c = 0; c < 6; c++)
            {
                int s = 0;
                for (int k : { 0, 2, 1, 3 })
                    s = std::min(std::max(s + (carriers >> k & 1 ? r.op[k * 6 + c][t] : 0), -8192), 8191);
                l += pan[c] & 2 ? s : 0, rt += pan[c] & 1 ? s : 0;
            }
            lead = OP_LEAD;
        }
        else if (opn2())
            l = r.left[t] * ref->scale(), rt = r.right[t] * ref->scale();
        else if (gChip == ChipType::OPN3L)
            l = r.left[t] * ref->scale(), rt = r.right[t] * ref->scale();
        else
            l = dac10(r.left[t]) * ref->scale(), rt = dac10(r.right[t]) * ref->scale();
        x.out += d.left[t - lead] != l || d.right[t - lead] != rt;
        x.loud += double(l) * l + double(rt) * rt;
    }
    if (((gChip == ChipType::OPN || gChip == ChipType::OPN2L) && !carriers) || opnb)
        x.out = 0, x.loud = 1e9;
    if (gVerbose && x.bad)
    {
        static const char* const name[] = { "S1", "S2", "S3", "S4" };
        printf("     %ld / %ld サンプル、差 %.1f dB、最初 %s ch%d [%d]", x.bad, x.total, x.db(), name[x.where / 6], x.where % 6 + 1, x.first);
        for (int i = 0; i < 6 && start + x.first + i < end; i++)
            printf(" %d/%d", d.op[x.where][start + x.first + i - OP_LEAD], r.op[x.where][start + x.first + i]);
        printf("\n");
    }
    return x;
}

struct Tally
{
    Result r;
    int songs = 0, count = 0;
    void run(const Writes& w, int samples, int carriers = 0, bool opnb = false)
    {
        const Result x = compare(w, samples, carriers, opnb);
        r.add(x);
        songs += x.bad || x.out;
        count++;
    }
    // 相手の音が無いときは、比べたことにならない
    void judge(const char* id, const std::string& what) const
    {
        const bool silent = r.signal < 1e6 || r.loud < 1e6;
        const bool ng = r.bad || r.out || silent;
        gItems++;
        gNg += ng;
        printf("%s %-4s %s : 違う曲 %d / %d", ng ? "NG" : "ok", id, what.c_str(), songs, count);
        if (silent)
            printf("、音が無い");
        if (r.bad)
            printf("、オペレータの食い違い %.2f%% (差 %.1f dB)", 100. * r.bad / r.total, r.db());
        if (r.out)
            printf("、左右の出力の食い違い %ld サンプル", r.out);
        printf("\n");
        fflush(stdout);
    }
};

// ---------------------------------------------------------------------------
//  曲の部品
// ---------------------------------------------------------------------------
int chan(int c) { return (c >= 3 ? 0x100 : 0) + c % 3; }
int slot(int c, int s) { static const int off[4] = { 0, 8, 4, 12 }; return chan(c) + off[s]; }
int keyReg(int c, int ops) { return ops << 4 | (c >= 3 ? 4 : 0) | c % 3; }

void setOp(Writes& w, int c, int s, int dtmul, int tl, int ksar, int dr, int sr, int slrr, int ssg = 0)
{
    const int o = slot(c, s);
    for (const auto& x : Writes{ { 0x30, dtmul }, { 0x40, tl }, { 0x50, ksar }, { 0x60, dr }, { 0x70, sr }, { 0x80, slrr }, { 0x90, ssg } })
        w.push_back({ x.first + o, x.second });
}

void setPitch(Writes& w, int c, int pitch)
{
    w.push_back({ 0xa4 + chan(c), pitch >> 8 });
    w.push_back({ 0xa0 + chan(c), pitch & 0xff });
}

void clear(Writes& w, int alg = 7)
{
    for (int c = 0; c < channels(); c++)
    {
        for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 127, 31, 0, 0, 15);
        w.push_back({ 0xb0 + chan(c), alg });
        w.push_back({ 0xb4 + chan(c), 0xc0 });
    }
}

struct Random
{
    std::mt19937 rng;
    explicit Random(uint32_t seed) : rng(seed) {}
    int operator()(uint32_t n) { return int(rng() % n); }
};

constexpr int A4 = 4 << 11 | 0x26a;

// ---------------------------------------------------------------------------
//  組
// ---------------------------------------------------------------------------
// 位相の増分を、直に比べる
void pitch()
{
    Random below(1);
    auto ref = makeRef();
    auto dut = makeDut();
    long bad = 0, total = 0;
    double worst = 0;
    std::string at;
    auto put = [&](int a, int v) { ref->write(a, v, nullptr); dut->write(a, v); };
    for (int k = 0; k < 1500; k++)
    {
        int pitch[6], dt[24];
        for (int c = 0; c < channels(); c++)
        {
            pitch[c] = below(0x4000);
            put(0xa4 + chan(c), pitch[c] >> 8);
            put(0xa0 + chan(c), pitch[c] & 0xff);
            for (int s = 0; s < 4; s++) put(0x30 + slot(c, s), dt[s * 6 + c] = below(128));
        }
        for (int i = 0; i < 3; i++) ref->step(nullptr), dut->step(nullptr);
        static const int order[4] = { 0, 2, 1, 3 };
        for (int i = 0; i < 24; i++)
        {
            if (i % 6 >= channels())
                continue;
            dut->op(i).Prepare();
            const int a = int(dut->op(i).pg_diff_), b = ref->inc(order[i / 6] * 6 + i % 6);
            total++;
            if (a == b)
                continue;
            bad++;
            const double cent = a && b ? std::fabs(1200 * std::log2(double(a) / b)) : 1200;
            if (cent >= worst)
            {
                char t[80];
                snprintf(t, sizeof(t), "ブロック %d F-Number %d 30h=%02X: %d / %d", pitch[i % 6] >> 11, pitch[i % 6] & 0x7ff, dt[i], a, b);
                worst = cent, at = t;
            }
        }
    }
    gItems++; gNg += bad != 0;
    printf("%s N5   位相の増分 : 違い %ld / %ld 通り", bad ? "NG" : "ok", bad, total);
    if (bad)
        printf("、最大 %.1f セント (%s)", worst, at.c_str());
    printf("\n");
}

void algorithm()
{
    static const int carriers[8] = { 8, 8, 8, 8, 10, 14, 14, 15 };
    Tally t;
    for (int alg = 0; alg < 8; alg++) for (int fb : { 0, 3, 7 })
    {
        Writes w;
        // YM2610 のチャンネル 1 は鳴らないので、2 を使う
        clear(w, alg);
        for (int s = 0; s < 4; s++) setOp(w, 1, s, 1 + s, 24, 31, 0, 0, 15);
        setPitch(w, 1, A4);
        w.push_back({ 0xb1, fb << 3 | alg });
        w.push_back({ 0x28, 0xf1 });
        t.run(w, 2000, carriers[alg]);
    }
    t.judge("N4", "アルゴリズムとフィードバック");
}

void envelope()
{
    Tally t;
    for (int k = 0; k < 24; k++)
    {
        Random below(k + 1);
        Writes w;
        clear(w);
        for (int c = 0; c < channels(); c++)
        {
            for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 0, below(4) << 6 | (8 + below(24)), below(32), below(32), below(256));
            setPitch(w, c, below(8) << 11 | (0x200 + below(0x600)));
        }
        for (int i = 0; i < 30; i++)
        {
            w.push_back({ 0x28, keyReg(below(channels()), i < 6 ? 15 : below(16)) });
            w.push_back({ wait, below(below(3) ? 60 : 900) });
        }
        t.run(w, 300, 15);
    }
    t.judge("N9", "エンベロープ (SSG-EG 無し)");
}

// OPN2 の相手も Nuked-OPNB にする。Nuked-OPN2 1.0.12 は、折り返しの向きを 1 サンプル早く使い、モード A・B・E・F で
// YM2608-LLE の YM2612 と YMF276-LLE から外れる (Nuked-OPNB の tests/opn2_ssgeg.c)
void ssgeg()
{
    for (int mode = 8; mode < 16; mode++)
    {
        Tally t;
        for (int ar : { 31, 20 }) for (int dr : { 16, 22, 28 }) for (int sl : { 0, 4, 15 })
        {
            Writes w;
            clear(w);
            for (int c = 0; c < channels(); c++)
            {
                for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 0, ar, dr + s, 14 + 2 * c, sl << 4 | 8, mode);
                setPitch(w, c, A4);
                w.push_back({ 0x28, keyReg(c, 15) });
            }
            w.push_back({ wait, 6000 });
            for (int c = 0; c < channels(); c++) w.push_back({ 0x28, keyReg(c, 0) });
            t.run(w, 500, 15, true);
        }
        char what[40];
        snprintf(what, sizeof(what), "SSG-EG %X", mode);
        t.judge(mode == 8 || mode == 12 ? "N1" : "N2", what);
    }

    // 繰り返す形で、離す時刻を 1 サンプルずつずらす。折り返しと離しが同じサンプルに重なる所も通る
    Tally t;
    for (int mode : { 8, 10, 12, 14 })
    {
        Writes w;
        clear(w);
        for (int c = 0; c < channels(); c++)
        {
            for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 0, 24 + s, 31, 31, 12, mode);
            setPitch(w, c, A4);
        }
        for (int i = 0; i < 240; i++)
        {
            w.push_back({ 0x28, keyReg(i % channels(), 15) });
            w.push_back({ wait, i });
            w.push_back({ 0x28, keyReg(i % channels(), 0) });
        }
        t.run(w, 300, 15, true);
    }
    t.judge("N2", "SSG-EG の折り返しと、離す時刻の重なり");
}

void lfo()
{
    if (gChip == ChipType::OPN)
        return;
    for (int am : { 0, 1 })
    {
        Tally t;
        for (int freq = 0; freq < 8; freq++) for (int k = 0; k < 2; k++)
        {
            Random below(freq + 1);
            Writes w;
            clear(w);
            for (int c = 0; c < channels(); c++)
            {
                for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 0, 31, am ? 0x80 : 0, 0, 15);
                setPitch(w, c, k ? (2 + c) << 11 | below(0x800) : A4);
                w.push_back({ 0xb4 + chan(c), 0xc0 | (am ? (1 + c % 3) << 4 : 2 + c) });
            }
            w.push_back({ 0x22, 8 | freq });
            for (int c = 0; c < channels(); c++) w.push_back({ 0x28, keyReg(c, 15) });
            t.run(w, freq < 5 ? 14000 : 8000);
        }
        t.judge("N6", am ? "LFO の AM" : "LFO の PM");
    }
}

void channel3()
{
    Tally t;
    for (int k = 0; k < 8; k++)
    {
        Random below(k + 1);
        Writes w;
        clear(w);
        for (int s = 0; s < 4; s++) setOp(w, 2, s, 1, 0, 0xc0 | 31, 14, 10, 0x48);
        setPitch(w, 2, below(8) << 11 | (0x200 + below(0x600)));
        for (int i = 0; i < 3; i++)
        {
            // F-Number の上位は、3 つで 1 つを使い回す
            if (i == 0 || k & 2)
                w.push_back({ 0xac + i, below(64) });
            w.push_back({ 0xa8 + i, below(256) });
        }
        w.push_back({ 0x27, k & 1 ? 0xc0 : 0x40 });
        w.push_back({ 0x28, 0xf2 });
        t.run(w, 4000, 15);
    }
    t.judge("N11", "CH3 の効果音モード");
}

void judge(const char* id, const char* what, bool ok)
{
    gItems++, gNg += !ok;
    printf("%s %-4s %s\n", ok ? "ok" : "NG", id, what);
}

// YMF288 には CSM が無い。タイマー A があふれても鳴らず、CH3 の TL と音程は普通のまま
void noCsm()
{
    FM::OPN3L c;
    c.Init(8000000, 48000, false, "?/");
    c.SetTimerInMix(true);
    auto peak = [&](int n) {
        int p = 0;
        for (int i = 0; i < n; i++)
        {
            FM::Sample b[2] = {};
            c.Mix(b, 1);
            p = std::max(p, std::abs(int(b[0])));
        }
        return p;
    };
    c.SetReg(0xb2, 7); c.SetReg(0xb6, 0xc0); c.SetReg(0xa6, A4 >> 8); c.SetReg(0xa2, A4 & 0xff);
    for (int s = 0; s < 4; s++) c.SetReg(0x32 + s * 4, 1), c.SetReg(0x42 + s * 4, 0x20), c.SetReg(0x52 + s * 4, 31), c.SetReg(0x82 + s * 4, 15);
    c.SetReg(0x24, 0xff); c.SetReg(0x25, 0); c.SetReg(0x27, 0x95);
    judge("N3", "CSM が無い：鍵が入らない", peak(4000) == 0);
    c.SetReg(0x27, 0); c.SetReg(0x28, 0xf2);
    const int plain = peak(4000);
    c.SetReg(0x27, 0x80);
    judge("N3", "CSM が無い：TL が外れない", plain > 1000 && std::abs(peak(4000) - plain) < 8);

    // 割り込みのフラグの制御は残っている。タイマー A のフラグが、110h の bit0 で隠れ、bit7 で消える
    c.SetReg(0x27, 0x05);
    peak(4000);
    const uint set = c.ReadStatusEx();
    c.SetReg(0x110, 0x01);
    const uint masked = c.ReadStatusEx();
    c.SetReg(0x110, 0x00);
    c.SetReg(0x27, 0x00);
    c.SetReg(0x110, 0x80);
    judge("-", "110h でフラグを隠し、消す", set == 1 && masked == 0 && c.ReadStatusEx() == 0);
}

void csm()
{
    if (gChip == ChipType::OPN3L)
        return noCsm();
    Tally t;
    for (int k = 0; k < 12; k++)
    {
        Random below(k + 1);
        Writes w;
        clear(w);
        for (int s = 0; s < 4; s++) setOp(w, 2, s, 1 + s, k & 1 ? 20 : 0, k & 2 ? 24 : 31, 14, 10, 0x48);
        // SSG-EG では、大きさが残っているうちに止まる。次の鍵で、フィードバックに前の音が残っていないか
        if (k >= 8)
        {
            for (int s = 0; s < 4; s++) setOp(w, 2, s, 1 + s, 0, 31, 31, 31, 15, 9);
            w.push_back({ 0xb2, 0x3f });
        }
        setPitch(w, 2, A4);
        for (int i = 0; i < 3; i++) w.push_back({ 0xac + i, A4 >> 8 }), w.push_back({ 0xa8 + i, A4 & 0xff });
        w.push_back({ 0x24, 0xe0 + below(28) }); w.push_back({ 0x25, below(4) });
        // モードを先に変えておく。TL が外れる所と鍵が入る所は、1 サンプル違う
        w.push_back({ 0x27, 0x80 });
        w.push_back({ 0x28, 0x02 });
        if (k & 4) w.push_back({ 0x28, 0xf2 });
        w.push_back({ 0x27, 0x95 });
        t.run(w, 6000, 15);
    }
    t.judge("N3", "CSM");
}

void output()
{
    Tally t;
    for (int k = 0; k < 8; k++)
    {
        Random below(k + 1);
        Writes w;
        clear(w);
        for (int c = 0; c < channels(); c++)
        {
            // 後ろの 4 曲は、最大の音で和を頭打ちにする。そのうち 2 曲は、足している途中でだけ越えることがある
            for (int s = 0; s < 4; s++) setOp(w, c, s, k < 6 ? 1 : 1 + below(6), k < 4 ? 10 + below(40) : 0, 31, 0, 0, 15);
            setPitch(w, c, A4 + (k < 4 ? below(600) : 0));
            w.push_back({ 0xb4 + chan(c), (k & 1 ? 3 : below(4)) << 6 });
        }
        for (int c = 0; c < channels(); c++) w.push_back({ 0x28, keyReg(c, 15) });
        t.run(w, 3000, 15);
    }
    t.judge("N8", gChip == ChipType::OPN ? "DAC に送る値" : "左右の出力");
}

void dac()
{
    if (!opn2())
        return;
    if (gChip == ChipType::OPN2L)
    {
        // 相手が無い。DAC の音だけなら、YM3438 と同じになる
        FM::OPN2C a;
        FM::OPN2L b;
        a.Init(8000000, 48000); b.Init(8000000, 48000);
        long bad = 0;
        for (int v = 0; v < 256; v++)
        {
            FM::Sample x[2] = {}, y[2] = {};
            for (int r : { 0x2b, 0x2a })
                a.SetReg(r, r == 0x2a ? v : 0x80), b.SetReg(r, r == 0x2a ? v : 0x80);
            a.Mix(x, 1); b.Mix(y, 1);
            bad += x[0] != y[0] || x[1] != y[1] || (v != 128 && !x[0]);
        }
        gItems++, gNg += bad > 0;
        printf("%s N8   DAC の音が YM3438 と同じ : 違う値 %ld / 256\n", bad ? "NG" : "ok", bad);
        return;
    }
    Tally t;
    for (int k = 0; k < 4; k++)
    {
        Random below(k + 1);
        Writes w;
        clear(w);
        for (int c = 0; c < channels(); c++)
        {
            for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 20 + below(40), 31, 0, 0, 15);
            setPitch(w, c, A4 + below(600));
            w.push_back({ 0xb4 + chan(c), c == 5 ? k << 6 : 0xc0 });
        }
        for (int c = 0; c < channels(); c++) w.push_back({ 0x28, keyReg(c, 15) });
        for (int i = 0; i < 400; i++)
        {
            if (below(8)) w.push_back({ 0x2a, below(256) });
            else          w.push_back({ 0x2b, below(3) ? 0x80 : 0 });
            w.push_back({ wait, below(8) });
        }
        t.run(w, 300);
    }
    t.judge("N8", "DAC");
}

// 発音中に書き換える
void song()
{
    struct Set { std::string what; int songs; std::vector<int> kinds; };
    const std::vector<Set> sets = {
        { "30h の書き換え", 4, { 0x30 } }, { "40h の書き換え", 4, { 0x40 } }, { "50h の書き換え", 4, { 0x50 } },
        { "60h の DR の書き換え", 4, { 0x60 } }, { "60h の AMON の書き換え", 4, { EARLY | 0x60 } }, { "70h の書き換え", 4, { 0x70 } },
        { "80h の書き換え", 4, { 0x80 } }, { "90h の書き換え", 4, { 0x90 } }, { "90h の反転の書き換え", 4, { EARLY | 0x90 } },
        { "A0h の書き換え", 4, { 0xa0 } }, { "B0h の ALG の書き換え", 4, { 0xb0 } }, { "B0h の FB の書き換え", 4, { EARLY | 0xb0 } },
        { "B4h の AMS・PMS の書き換え", 4, { 0xb4 } }, { "B4h の左右の書き換え", 4, { PAN | 0xb4 } }, { "22h の書き換え", 4, { 0x22 } },
        { "21h の bit3 の書き換え", 4, { 0x21 } },
        { "乱数の曲", 24, { 0x30, 0x40, 0x50, 0x60, EARLY | 0x60, 0x70, 0x80, 0x90, EARLY | 0x90, 0xa0, 0xb0, EARLY | 0xb0, 0xb4, PAN | 0xb4, 0x22 } },
    };
    for (const auto& set : sets)
    {
        if (gChip == ChipType::OPN && (set.kinds[0] & 0xff) == 0xb4)
            continue;
        Tally t;
        for (int k = 0; k < set.songs; k++)
        {
            Random below(k + 1);
            auto tl = [&] { return below(3) ? below(48) : below(128); };
            auto ksar = [&] { return below(4) << 6 | (below(3) ? 20 + below(12) : below(32)); };
            // Nuked-OPN2 とは、SSG-EG が食い違う (ssgeg を参照)
            auto ssg = [&] { return opn2() || below(3) ? 0 : 8 | below(8); };
            const bool lfo = gChip != ChipType::OPN;
            int dr[24], eg[24], pitch[6], ms[6], alg[6];
            Writes w;
            clear(w);
            for (int c = 0; c < channels(); c++)
            {
                for (int i = 0; i < 4; i++)
                {
                    int& d = dr[c * 4 + i] = below(lfo ? 256 : 32);
                    setOp(w, c, i, below(128), tl(), ksar(), d, below(32), below(256), eg[c * 4 + i] = ssg());
                }
                setPitch(w, c, pitch[c] = below(0x4000));
                w.push_back({ 0xb0 + chan(c), alg[c] = below(64) });
                w.push_back({ 0xb4 + chan(c), ms[c] = lfo ? 0xc0 | below(64) : 0xc0 });
            }
            if (lfo)
                w.push_back({ 0x22, 8 | below(8) });
            for (int c = 0; c < channels(); c++) w.push_back({ 0x28, keyReg(c, 15) });
            for (int i = 0; i < 300; i++)
            {
                const int c = below(channels()), op = below(4), at = slot(c, op);
                int& d = dr[c * 4 + op];
                int& g = eg[c * 4 + op];
                const int kind = below(5) ? set.kinds[below(uint32_t(set.kinds.size()))] : 0x28;
                switch (kind)
                {
                case 0x28: w.push_back({ 0x28, keyReg(c, below(3) ? 15 * below(2) : below(16)) }); break;
                case 0x21: w.push_back({ 0x21, below(3) ? 0 : 8 }); break;
                case 0x30: w.push_back({ kind + at, below(128) }); break;
                case 0x40: w.push_back({ kind + at, tl() }); break;
                case 0x50: w.push_back({ kind + at, ksar() }); break;
                case 0x60: w.push_back({ kind + at, d = (d & 0x80) | below(32) }); break;
                case 0x70: w.push_back({ kind + at, below(32) }); break;
                case 0x80: w.push_back({ kind + at, below(256) }); break;
                case 0x90:
                    for (const bool inverted = (g & 0xc) == 0xc; ; )
                    {
                        g = ssg();
                        if (((g & 0xc) == 0xc) == inverted)
                            break;
                    }
                    w.push_back({ kind + at, g });
                    break;
                // KSR を変えないように、上の 4 ビットは残す
                case 0xa0: setPitch(w, c, pitch[c] = (pitch[c] & 0x3f80) | below(128)); break;
                case 0xb0: w.push_back({ kind + chan(c), alg[c] = (alg[c] & 0x38) | below(8) }); break;
                case EARLY | 0xb0: w.push_back({ kind + chan(c), alg[c] = (alg[c] & 7) | below(8) << 3 }); break;
                case EARLY | 0x90: if (!(g & 1)) w.push_back({ kind + at, g ^= 4 }); break;
                case EARLY | 0x60: if (lfo) w.push_back({ kind + at, d ^= 0x80 }); break;
                case 0x22: if (lfo) w.push_back({ 0x22, below(16) }); break;
                case 0xb4: if (lfo) w.push_back({ kind + chan(c), ms[c] = (ms[c] & 0xc0) | below(64) }); break;
                case PAN | 0xb4: if (lfo) w.push_back({ kind + chan(c), ms[c] = (ms[c] & 0x3f) | below(4) << 6 }); break;
                }
                w.push_back({ wait, below(below(4) ? 20 : 200) });
            }
            t.run(w, 300);
        }
        t.judge("N12", set.what);
    }

    // F-Number の上位とブロックは、チャンネルで 1 つを使い回す
    Tally t;
    for (int k = 0; k < 4; k++)
    {
        Random below(k + 1);
        Writes w;
        clear(w);
        for (int c = 0; c < channels(); c++)
        {
            for (int s = 0; s < 4; s++) setOp(w, c, s, 1, 20, 31, 0, 0, 15);
            setPitch(w, c, A4);
            w.push_back({ 0x28, keyReg(c, 15) });
        }
        for (int i = 0; i < 60; i++)
        {
            w.push_back({ (below(2) ? 0xa4 : 0xa0) + chan(below(channels())), below(64) });
            w.push_back({ wait, below(60) });
        }
        t.run(w, 300, 15);
    }
    t.judge("N13", "A4h〜A6h の使い回し");
}

// 相手を使わず、1 サンプルずつ合成した結果と、まとめて合成した結果を比べる
void block()
{
    long bad = 0, total = 0;
    double loud = 0;
    for (int k = 0; k < 8; k++)
    {
        Random below(k + 1);
        auto a = makeDut(), b = makeDut();
        auto put = [&](int addr, int v) { a->write(addr, v); b->write(addr, v); };
        auto run = [&](int n) {
            std::vector<FM::Sample> x(n * 2), y(n * 2);
            a->mix(x.data(), n);
            for (int i = 0; i < n; i++) b->mix(&y[i * 2], 1);
            for (int i = 0; i < n * 2; i++) bad += x[i] != y[i], loud += double(y[i]) * y[i];
            total += n;
        };
        for (int i = 0x30; i < 0xa0; i++) for (int part : { 0, 0x100 })
            put(part + i, (i & 0xf0) == 0x40 ? below(60) : (i & 0xf0) == 0x90 ? below(2) * below(16) : below(256));
        put(0x24, 0xf0); put(0x27, k & 1 ? 0x95 : 0x15); put(0x22, 8 | below(8));
        for (int i = 0; i < 300; i++)
        {
            const int c = below(channels());
            switch (below(4))
            {
            case 0: put(0xa4 + chan(c), below(64)); put(0xa0 + chan(c), below(256)); break;
            case 1: put(0xb0 + chan(c), below(64)); put(0xb4 + chan(c), below(256)); break;
            default: put(0x28, keyReg(c, below(3) ? 15 * below(2) : below(16))); break;
            }
            run(1 + below(below(8) ? 200 : 3000));
        }
    }
    const bool ng = bad || loud < 1e6;
    gItems++; gNg += ng;
    printf("%s -    まとめて合成した結果 : 違い %ld / %ld サンプル%s\n", ng ? "NG" : "ok", bad, total, loud < 1e6 ? "、音が無い" : "");
}

// 相手を使わない。チップでは起きない、サンプルを進めずに続けて書いた鍵
void key()
{
    auto start = [](Dut& d, int ar) {
        Writes w;
        for (int s = 0; s < 4; s++) setOp(w, 1, s, 1, 0, ar, 16, 16, 0x24);
        setPitch(w, 1, A4);
        w.push_back({ 0xb1, 7 });
        for (const auto& x : w) d.write(x.first, x.second);
        for (int i = 0; i < 10; i++) d.step(nullptr);
    };
    auto judge = [](const char* what, int ok) {
        gItems++; gNg += ok != 4;
        printf("%s -    %s : 4 つのうち %d\n", ok == 4 ? "ok" : "NG", what, ok);
    };
    int again = 0, pressed = 0, released = 0;
    auto d = makeDut();
    start(*d, 31);
    d->write(0x28, 0xf1);
    for (int i = 0; i < 2000; i++) d->step(nullptr);
    int before[4];
    for (int s = 0; s < 4; s++) before[s] = d->op(s * 6 + 1).eg_level_;
    d->write(0x28, 0x01); d->write(0x28, 0xf1);
    for (int i = 0; i < 3; i++) d->step(nullptr);
    for (int s = 0; s < 4; s++) again += before[s] > 50 && d->op(s * 6 + 1).eg_level_ < 8;
    judge("離してすぐ鳴らすと、鳴らし直す", again);

    // EG の時計は 3 サンプルで進む。どの位相でも、S1 は 3 サンプル目、ほかは 2 サンプル目に離れる
    for (int s = 0; s < 4; s++)
    {
        bool sounds = true, releases = true;
        for (int phase = 0; phase < 3; phase++) for (int ar : { 31, 16 })
        {
            d = makeDut();
            start(*d, ar);
            for (int i = 0; i < phase; i++) d->step(nullptr);
            auto& op = d->op(s * 6 + 1);
            d->write(0x28, 0xf1); d->write(0x28, 0x01);
            for (int i = 0; i < (s ? 1 : 2); i++) d->step(nullptr);
            sounds &= op.eg_phase_ == FM::Operator::attack;
            d->step(nullptr);
            releases &= op.eg_phase_ == FM::Operator::release;
        }
        pressed += sounds;
        released += releases;
    }
    judge("鳴らしてすぐ離すと、鳴る", pressed);
    judge("鳴らしてすぐ離すと、1 サンプルで離れる", released);
}

// 2Dh〜2Fh。書いた順で、どの分周になるか (0 が 1/6、1 が 1/3、2 が 1/2)。2Eh の後の 2Dh で戻らないことは、YM2608 の実チップで確かめた
template<class Chip> void prescaler(bool fixed, const char* what)
{
    const std::pair<std::vector<int>, int> cases[] = {
        { {}, 0 }, { { 0x2d }, 0 }, { { 0x2e }, 1 }, { { 0x2d, 0x2e }, 1 }, { { 0x2d, 0x2e, 0x2d }, 1 }, { { 0x2f }, 2 },
        { { 0x2d, 0x2e, 0x2f }, 2 }, { { 0x2d, 0x2e, 0x2f, 0x2d }, 0 }, { { 0x2f, 0x2d, 0x2e }, 1 },
    };
    int bad = 0;
    for (const auto& x : cases)
    {
        Chip c;
        c.Init(8000000, 48000);
        for (int r : x.first) c.SetReg(r, 0);
        bad += c.prescale != (fixed ? 0 : x.second);
    }
    judge("N15", what, bad == 0);
}
void prescalers()
{
    if (gChip == ChipType::OPN) prescaler<FM::OPN>(false, "分周の書き込みの順");
    if (gChip == ChipType::OPNA) prescaler<FM::OPNA>(false, "分周の書き込みの順");
    if (gChip == ChipType::OPN3L) prescaler<FM::OPN3L>(true, "分周は変わらない");
}

const std::pair<const char*, void (*)()> kGroups[] = {
    { "pitch", pitch }, { "alg", algorithm }, { "eg", envelope }, { "ssgeg", ssgeg }, { "lfo", lfo }, { "ch3", channel3 }, { "csm", csm },
    { "out", output }, { "dac", dac }, { "song", song }, { "block", block }, { "key", key }, { "prescale", prescalers },
};

int usage()
{
    fprintf(stderr, "usage: opn_cmp <OPN|OPNA|OPNB|OPNBB|OPN3L|OPN2|OPN2C|OPN2L> [--only <組>] [-v]\n組:");
    for (const auto& g : kGroups)
        fprintf(stderr, " %s", g.first);
    fprintf(stderr, "\n");
    return 2;
}

} // namespace

int main(int argc, char** argv)
{
    Console console;
    std::string only;
    if (argc < 2)
        return usage();
    bool known = false;
    for (int i = 0; i < 8; i++)
        if (!strcmp(argv[1], kNames[i]))
            gChip = ChipType(i), known = true;
    if (!known)
        return usage();
    for (int i = 2; i < argc; i++)
    {
        const std::string a = argv[i];
        if (a == "-v")
            gVerbose = true;
        else if (a == "--only" && i + 1 < argc)
            only = argv[++i];
        else
            return usage();
    }
    bool any = false;
    for (const auto& g : kGroups)
        if (only.empty() || only == g.first)
            g.second(), any = true;
    if (!any)
        return usage();
    printf("%d 項目のうち、違い %d\n", gItems, gNg);
    return gNg ? 1 : 0;
}
