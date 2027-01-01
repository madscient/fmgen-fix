// OPM・OPP・OPZ を、ymfm と標本ごとに比べる。
//
// 使い方: opm_cmp <OPM|OPP|OPZ> [--dut <fmgen|ymfm:OPM|ymfm:OPP|ymfm:OPZ>] [--only <組>] [-v]
//   --dut を省くと fmgen。ymfm:<チップ> を渡すと、比べられる側も ymfm にする
//   (同じチップなら違いは 0、別のチップなら違う項目だけが NG になる。判定の点検に使う)
//   --only <組> で、その組だけを走らせる。組は pitch、eg、lfo、noise、level、csm、test、timer、ramp、
//   nuked、trace、song
//   後ろの 3 つは Nuked-OPM と比べる。ymfm はオペレータの間の遅れや、エンベロープと LFO の細かい動きを
//   省いているので、波形の相手にならない。--dut に ymfm を渡したときは、--only で選んだときだけ走る
//   -v で、項目ごとの値を全部出す
//
// どちらもチップ本来のレート (1 標本 = 64 クロック) で動かす。項目の番号は doc/plan.md のもの。
// 終了コードは、違いが無ければ 0、あれば 1、使い方の誤りや未実装は 2。
//
// 内部の値 (位相、エンベロープ) を読むため、private と protected を public に置き換えて
// ビルドする (CMakeLists.txt)。fmgen の内部の名前を使うのは FmgenOpm だけ。

#include <algorithm>
#include <cmath>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <memory>
#include <random>
#include <set>
#include <string>
#include <vector>

#include "console.h"

#include "ymfm_opm.h"
#include "ymfm_opz.h"

#include "types.h"
#include "fmgen.h"
#include "opm.h"
#include "opp.h"
#include "opz.h"

#ifdef NUKED_OPM_H
extern "C" {
#include NUKED_OPM_H
}
#endif

namespace {

constexpr uint32_t CLOCK = 4000000;
constexpr uint32_t RATE = CLOCK / 64;

enum class ChipType { OPM, OPP, OPZ };
const char* const kNames[] = { "OPM", "OPP", "OPZ" };

// ---------------------------------------------------------------------------
//  音源の口。見るのはチャンネル 0 の C2 (番地 +18h)
// ---------------------------------------------------------------------------
class Side
{
public:
    virtual ~Side() {}
    virtual void write(int addr, int data) = 0;
    virtual void step() = 0;
    virtual double phase() const = 0;       // 周期の数。1 周で 1 増え、途中で折り返してよい
    virtual double phaseWrap() const = 0;   // phase() が折り返す値
    virtual int eg() const = 0;             // 減衰量 (0〜1023、96 dB)
    virtual int egRate() const = 0;         // いまの段階の速さ (0〜63)
    virtual double amDb() const = 0;        // LFO の AM による減衰 (dB)
    virtual int tl() const = 0;             // いまの TL (1/8 段の単位)
    virtual int status() = 0;               // タイマーのフラグ (bit0 が A、bit1 が B)
    virtual void advanceLfo(int) {}         // LFO と乱数器だけを、この数の標本だけ先に進める
    int out = 0, outRight = 0;
};

class YmfmTimers : public ymfm::ymfm_interface
{
public:
    void ymfm_set_timer(uint32_t n, int32_t clocks) override { m_left[n] = clocks < 0 ? -1 : clocks; }
    void advance(int clocks)
    {
        for (int n = 0; n < 2; n++)
        {
            if (m_left[n] < 0)
                continue;
            m_left[n] -= clocks;
            if (m_left[n] > 0)
                continue;
            const int64_t over = m_left[n];
            m_left[n] = -1;
            m_engine->engine_timer_expired(n);
            if (m_left[n] >= 0)
                m_left[n] += over;
        }
    }
private:
    int64_t m_left[2] = { -1, -1 };
};

template<class Chip>
class YmfmSide : public Side
{
public:
    YmfmSide() : m_chip(m_intf) { m_chip.reset(); }
    void write(int addr, int data) override
    {
        m_chip.write_address(uint8_t(addr));
        m_chip.write_data(uint8_t(data));
    }
    void step() override
    {
        typename Chip::output_data o;
        m_chip.generate(&o, 1);
        out = o.data[0];
        outRight = o.data[1];
        m_intf.advance(64);
    }
    double phase() const override { return op().m_phase / double(1 << 20); }
    double phaseWrap() const override { return 4096; }
    int eg() const override { return op().debug_eg_attenuation(); }
    int egRate() const override { return op().m_cache.eg_rate[op().debug_eg_state()]; }
    double amDb() const override { return m_chip.m_fm.regs().lfo_am_offset(0) * 96. / 1024; }
    int tl() const override { return op().m_cache.total_level; }
    int status() override { return m_chip.read_status() & 3; }
private:
    auto& op() const { return *m_chip.m_fm.debug_operator(24); }
    YmfmTimers m_intf;
    mutable Chip m_chip;
};

template<class Chip>
class FmgenSide : public Side
{
public:
    FmgenSide()
    {
        m_chip.Init(CLOCK, RATE);
        m_chip.SetTimerInMix(true);
    }
    void write(int addr, int data) override { m_chip.SetReg(addr, data); }
    void step() override
    {
        FM::Sample b[2] = { 0, 0 };
        m_chip.Mix(b, 1);
        out = b[0];
        outRight = b[1];
    }
    double phase() const override { return op().pg_count_ / double(1 << 29); }
    double phaseWrap() const override { return 8; }
    int eg() const override { return op().eg_last_; }       // このサンプルの出力に使った値
    int egRate() const override { return op().eg_rate_; }
    double amDb() const override { return op().ams_[m_chip.chip.GetAM(op().amlast_)] / 8. * 96 / 1024; }
    int tl() const override { return op().tl_; }
    int status() override { return m_chip.ReadStatus(); }
    void advanceLfo(int samples) override { m_chip.ClockLFO(samples); }
private:
    FM::Operator& op() const { return m_chip.ch[0].op[3]; }
    mutable Chip m_chip;
};

class FmgenOpz : public Side
{
public:
    FmgenOpz()
    {
        m_chip.Init(CLOCK, RATE);
        m_chip.SetTimerInMix(true);
    }
    void write(int addr, int data) override { m_chip.SetReg(addr, data); }
    void step() override
    {
        FM::Sample b[2] = { 0, 0 };
        m_chip.Mix(b, 1);
        out = b[0];
        outRight = b[1];
    }
    double phase() const override { return op().pg_ / double(1 << 20); }
    double phaseWrap() const override { return 1; }
    int eg() const override { return op().level_ >> 2; }
    int egRate() const override { return op().GetRate(op().phase_, false, true); }
    double amDb() const override
    {
        const auto& ch = m_chip.ch_[0];
        return ch.ams && op().amon_ ? (m_chip.am_[ch.amlfo][0] >> (3 - ch.ams)) * 96. / 4096 : 0;
    }
    int tl() const override { return op().tl_; }
    int status() override { return m_chip.ReadStatus(); }
private:
    FM::OPZOperator& op() const { return m_chip.ch_[0].op[3]; }
    mutable FM::OPZ m_chip;
};

std::unique_ptr<Side> makeYmfm(ChipType t)
{
    switch (t)
    {
    case ChipType::OPM: return std::make_unique<YmfmSide<ymfm::ym2151>>();
    case ChipType::OPP: return std::make_unique<YmfmSide<ymfm::ym2164>>();
    case ChipType::OPZ: return std::make_unique<YmfmSide<ymfm::ym2414>>();
    }
    return nullptr;
}

std::unique_ptr<Side> makeFmgen(ChipType t)
{
    switch (t)
    {
    case ChipType::OPM: return std::make_unique<FmgenSide<FM::OPM>>();
    case ChipType::OPP: return std::make_unique<FmgenSide<FM::OPP>>();
    case ChipType::OPZ: return std::make_unique<FmgenOpz>();
    }
    return nullptr;
}

ChipType gChip = ChipType::OPM;
bool gVerbose = false;
std::function<std::unique_ptr<Side>()> gMakeDut;

// ---------------------------------------------------------------------------
//  2 つの音源に同じ書き込みをする
// ---------------------------------------------------------------------------
struct Pair
{
    std::unique_ptr<Side> d, r;     // 比べられる側と、相手の ymfm

    Pair() : d(gMakeDut()), r(makeYmfm(gChip))
    {
        if (gChip == ChipType::OPZ)
        {
            w(0x15, 0x01);          // 30h の bit0 を取り込めるようにする
            w(0x0a, 0x04);          // 30h の bit0 = 1 で左右の両方に出す
        }
        for (int c = 0; c < 8; c++)
        {
            con(c, 0, 7);
            kf(c, 0);
        }
        for (int i = 0x60; i < 0x80; i++) w(i, 0x7f);
        for (int i = 0xe0; i < 0x100; i++) w(i, 0x0f);
        run(2000);
    }
    void w(int a, int v) { d->write(a, v); r->write(a, v); }
    void step() { d->step(); r->step(); }
    void run(int n) { while (n-- > 0) step(); }

    void con(int c, int fb, int alg) { w(0x20 + c, (gChip == ChipType::OPZ ? 0x00 : 0xc0) | fb << 3 | alg); }
    void kf(int c, int v) { w(0x30 + c, v << 2 | (gChip == ChipType::OPZ ? 1 : 0)); }

    // チャンネル 0 の C2 だけを鳴らす音
    void voice(int ar, int d1r, int d1l, int rr, int ks, int kc, int c0 = 0)
    {
        w(0x28, kc); kf(0, 0);
        w(0x58, 0x01); w(0x78, 0);
        w(0x98, ks << 6 | ar); w(0xb8, d1r); w(0xd8, c0); w(0xf8, d1l << 4 | rr);
    }
    void on() { w(0x08, 0x40); }
    void off() { w(0x08, 0x00); }
};

double cycles(const Side& s, double before)
{
    double v = s.phase() - before;
    return v < 0 ? v + s.phaseWrap() : v;
}

double cents(double a, double b) { return 1200 * std::log2(a / b); }

// ---------------------------------------------------------------------------
//  判定
// ---------------------------------------------------------------------------
int gItems = 0, gNg = 0;

void judge(const char* id, const char* what, double worst, double tol, const char* unit, const char* fmt = "", ...)
{
    char note[256];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(note, sizeof(note), fmt, ap);
    va_end(ap);
    const bool ng = !(worst <= tol);
    gItems++;
    gNg += ng;
    printf("%s %-4s %s : 最大の差 %.2f %s (許容 %.2f)%s%s\n", ng ? "NG" : "ok", id, what, worst, unit, tol, *note ? "  " : "", note);
}

void verbose(const char* fmt, ...)
{
    if (!gVerbose)
        return;
    va_list ap;
    va_start(ap, fmt);
    vprintf(fmt, ap);
    va_end(ap);
}

// ---------------------------------------------------------------------------
//  項目
// ---------------------------------------------------------------------------
void pitch()
{
    double worst[4] = {};
    Pair p;
    p.w(0x98, 31);
    for (int dt2 = 0; dt2 < 4; dt2++)
    {
        for (int kc = 0; kc < 0x80; kc++)
        {
            for (int k = 0; k < 64; k++) for (int dt1 = 0; dt1 < 8; dt1++) for (int mul : { 0, 1, 5 })
            {
                // KF の全部を見るのは DT1 0 のときだけ
                if (dt1 && k != 0 && k != 21 && k != 63)
                    continue;
                p.w(0x28, kc); p.kf(0, k); p.w(0x58, dt1 << 4 | mul); p.w(0xd8, dt2 << 6);
                p.on();
                p.step();
                const double pd = p.d->phase(), pr = p.r->phase();
                p.step();
                const double c = cents(cycles(*p.d, pd), cycles(*p.r, pr));
                worst[dt2] = std::max(worst[dt2], std::fabs(c));
                if (k == 0 && dt1 == 0 && mul == 1 && kc == 0x4a)
                    verbose("     DT2 %d KC %02X MUL 1: %+.2f セント\n", dt2, kc, c);
                p.off();
            }
        }
    }
    judge("M17", "音程 (DT2 0、DT1 と KF と MUL を含む)", worst[0], 0.01, "セント");
    judge("M3", "音程 (DT2 1〜3)", std::max({ worst[1], worst[2], worst[3] }), 0.01, "セント",
          "DT2 1・2・3: %.2f・%.2f・%.2f", worst[1], worst[2], worst[3]);
}

void ksr()
{
    double worst[2] = {};
    for (int dt2 = 0; dt2 < 4; dt2++) for (int kc = 0; kc < 0x80; kc++)
    {
        const bool gap = (kc & 3) == 3;
        static Pair p;
        p.voice(31, 5, 15, 15, 3, kc, dt2 << 6);
        p.on();
        p.run(4);
        const int diff = std::abs(p.d->egRate() - p.r->egRate());
        if (gap || dt2)
            worst[gap] = std::max(worst[gap], double(diff));
        else if (diff)
            worst[0] = 99;
        p.off();
        p.run(2);
    }
    judge("M4", "KSR (DT2 を使う音)", worst[0], 0, "段");
    judge("M5", "KSR (無い音名の KC)", worst[1], 0, "段");
}

// 目標の減衰量に着くまでの標本数
int reach(Pair& p, bool dut, bool attack, int limit)
{
    Side& s = dut ? *p.d : *p.r;
    bool peaked = attack;
    for (int i = 0; i < limit; i++)
    {
        s.step();
        if (!peaked && s.eg() < 64)
            peaked = true;
        if (attack ? s.eg() <= 0 : (peaked && s.eg() >= 256))
            return i;
    }
    return -1;
}

// 奇数の速さは、KS 3 とキーコード 1 で 1 を足して作る
void rateVoice(Pair& p, int rate, bool attack)
{
    const int odd = rate & 1, r = rate / 2;
    p.voice(attack ? r : 31, attack ? 0 : r, attack ? 0 : 15, 15, odd ? 3 : 0, odd ? 0x04 : 0x00);
}

// 速さ 2〜7 は、ymfm が実チップと違うので、Nuked-OPM と比べる (nukedEnvelope)。
// ymfm は、段階の見直しと減衰量の書き換えが同時で、速さ 48 からの並びも Nuked-OPM と違う。
// その分の、時計の 3 目盛り (9 標本) までのずれは見ない
void envelope()
{
    struct Group { const char* id; const char* what; bool attack; int lo, hi; double tol; };
    static const Group g[] = {
        { "M19", "減衰の時間 (速さ 8〜59)",  false,  8, 59, 0 },
        { "M6", "減衰の時間 (速さ 60〜63)", false, 60, 63, 0 },
        { "M9", "アタックの時間 (速さ 8〜59)", true, 8, 59, 0 },
        { "M8", "アタックの時間 (速さ 60〜63)", true, 60, 63, 0 },
    };
    for (const Group& e : g)
    {
        double worst = 0;
        int at = 0;
        for (int rate = e.lo; rate <= e.hi; rate++)
        {
            Pair p;
            rateVoice(p, rate, e.attack);
            p.on();
            const int limit = 8000000 >> (rate / 4);
            const int a = reach(p, true, e.attack, limit), b = reach(p, false, e.attack, limit);
            double diff = 1000;
            if (a >= 0 && b >= 0)
                diff = std::max(std::abs(a - b) - 9, 0) * 100. / std::max(b, 3);
            verbose("     %s %2d: %d / %d\n", e.attack ? "アタック" : "減衰", rate, a, b);
            if (diff > worst)
                worst = diff, at = rate;
        }
        judge(e.id, e.what, worst, e.tol, "%", worst > e.tol ? "速さ %d" : "", at);
    }
}

void rekey()
{
    // リリースの途中で打ち直したときの、減衰量の動き
    double worst = 0;
    for (int ar : { 16, 24, 31 }) for (int wait : { 60, 400, 1500 })
    {
        Pair p;
        p.voice(31, 0, 0, 8, 0, 0x4a);
        p.on(); p.run(200);
        p.w(0x98, ar);
        p.off(); p.run(wait);
        p.on();
        int md = 0, mr = 0;
        for (int i = 0; i < 300; i++)
        {
            p.step();
            md = std::max(md, p.d->eg());
            mr = std::max(mr, p.r->eg());
        }
        verbose("     打ち直し AR %d 待ち %d: 減衰量の最大 %d / %d\n", ar, wait, md, mr);
        worst = std::max(worst, std::abs(md - mr) * 96. / 1024);
    }
    judge("-", "打ち直しの後の、いちばん小さい音", worst, 0.4, "dB");
}

void lfo()
{
    double rate = 0;
    for (int lf : { 0x80, 0xa3, 0xc7, 0xcf, 0xd0, 0xe8, 0xff })
    {
        double period[2];
        for (int k = 0; k < 2; k++)
        {
            Pair p;
            p.voice(31, 0x80, 0, 15, 0, 0x4a);
            p.w(0x38, 0x03); p.w(0x18, lf); p.w(0x1b, 0); p.w(0x19, 0x7f); p.w(0x19, 0x80);
            p.on(); p.run(4);
            Side& s = k ? *p.r : *p.d;
            const int n = int(std::pow(2., 30) / ((16 + (lf & 15)) << (lf >> 4)) * 5) + 2000;
            double prev = s.amDb();
            int first = -1, last = -1, count = 0;
            for (int i = 0; i < n; i++)
            {
                s.step();
                const double v = s.amDb();
                if (v > prev + 30)
                {
                    if (first < 0) first = i; else count++;
                    last = i;
                }
                prev = v;
            }
            period[k] = count ? double(last - first) / count : -1;
        }
        verbose("     LFRQ %02X: 周期 %.1f / %.1f 標本\n", lf, period[0], period[1]);
        rate = std::max(rate, std::fabs(period[0] / period[1] - 1) * 100);
    }
    // ymfm の LFO は 1 標本ごとに動くが、チップは 8 標本の枠で動く。ここから下は、その差を許して
    // 見る。正確な値は song の組で見る
    judge("-", "LFO の周期", rate, 0.2, "%");

    // 1 周期の間の、揺れの形。LFO はテストレジスタで頭にそろえる
    const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
    double am = 0, pm[3] = {}, base;
    {
        // 揺れていない音の、1 標本あたりの周期の数
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        p.on(); p.step();
        const double x = p.r->phase();
        p.step();
        base = cycles(*p.r, x);
    }
    for (int wf = 0; wf < 3; wf++) for (int depth : { 32, 64, 127 }) for (int sens = 1; sens < 8; sens++)
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xc0); p.w(0x1b, wf); p.w(0x19, 0x80 | depth); p.w(0x19, depth);
        p.w(0x38, sens << 4 | (sens & 3));
        p.on(); p.w(test, 2); p.run(4); p.w(test, 0);
        std::string line;
        double worstPm = 0;
        for (int i = 0; i < 16; i++)
        {
            p.run(511);
            const double a = p.d->phase(), b = p.r->phase();
            p.step();
            const double cd = cents(cycles(*p.d, a), base), cr = cents(cycles(*p.r, b), base);
            worstPm = std::max(worstPm, std::fabs(cd - cr));
            am = std::max(am, std::fabs(p.d->amDb() - p.r->amDb()));
            char t[32];
            snprintf(t, sizeof(t), " %.0f/%.0f", cd, cr);
            line += t;
            p.run(512);
        }
        if (sens == 7)
            verbose("     W%d 深さ %3d PMS 7:%s\n", wf, depth, line.c_str());
        pm[wf] = std::max(pm[wf], worstPm);
    }
    // ymfm は LFO の値の置き方と負の側の端数が Nuked-OPM と違う。PM は値の 2 つ分 (PMS 7 で
    // 12.5 セントと、音程の切り捨て)、AM は 1 つ分 (AMS 3 で 0.38 dB) を許す。正確な値は nuked の
    // 組で見る
    constexpr double kPmTolerance = 16;
    judge("M1", "PM の形と深さ (のこぎり波)", pm[0], kPmTolerance,  "セント");
    judge("M1", "PM の形と深さ (矩形波)", pm[1], kPmTolerance,  "セント");
    judge("M1", "PM の形と深さ (三角波)", pm[2], kPmTolerance,  "セント");
    judge("-", "AM の形と深さ", am, 0.38, "dB");

    // 音域の端での頭打ち。矩形波で、上と下に最大まで揺らす。DT2 が入ると ymfm は止まる順が
    // Nuked-OPM と違うので、nuked の組で見る
    double edge = 0;
    for (int kc : { 0x00, 0x04, 0x0e, 0x6e, 0x7e, 0x7f })
    {
        Pair p;
        p.voice(31, 0, 0, 15, 0, kc);
        p.kf(0, 63);
        p.w(0x18, 0xe0); p.w(0x1b, 1); p.w(0x19, 0xff); p.w(0x38, 0x70);
        p.on(); p.run(4);
        for (int i = 0; i < 16; i++)
        {
            const double a = p.d->phase(), b = p.r->phase();
            p.step();
            edge = std::max(edge, std::fabs(cents(cycles(*p.d, a), cycles(*p.r, b))));
            p.run(511);
        }
    }
    judge("M1", "PM の、音域の端での頭打ち", edge, kPmTolerance, "セント");

    // 鳴っていない間も LFO が進むか。黙らせてから鳴らし、AM の位置を比べる
    double silent = 0;
    for (int wait : { 100, 1777, 5000 })
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xd8); p.w(0x1b, 2); p.w(0x19, 0x7f); p.w(0x38, 0x03);
        p.run(wait);
        p.on();
        for (int i = 0; i < 6000; i++)
        {
            p.step();
            silent = std::max(silent, std::fabs(p.d->amDb() - p.r->amDb()));
        }
    }
    judge("M20", "鳴っていない間の LFO の進み", silent, 1.5,  "dB");

    // LFO を止めるビット (テストレジスタの bit1) を立てたままの、AM の掛かり方
    double hold = 0;
    for (int wf : { 0, 1, 2 })
    {
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xe0); p.w(0x1b, wf); p.w(0x19, 0x7f); p.w(0x38, 0x01);
        p.on(); p.run(1000);
        p.w(test, 2); p.run(100);
        double e[2] = {};
        for (int i = 0; i < 4000; i++)
        {
            p.step();
            e[0] += double(p.d->out) * p.d->out;
            e[1] += double(p.r->out) * p.r->out;
        }
        hold = std::max(hold, std::fabs(10 * std::log10(e[0] / e[1])));
    }
    judge("M18", "LFO を止めている間の AM", hold, 0.1, "dB");
}

void noise()
{
    double worst = 0, level = 0;
    int at = 0;
    for (int nf : { 0, 8, 16, 24, 28, 30, 31 })
    {
        Pair p;
        p.w(0x2f, 0x4a); p.w(0x5f, 1); p.w(0x7f, nf == 16 ? 16 : 0); p.w(0x9f, 31);
        p.w(0xbf, 0); p.w(0xdf, 0); p.w(0xff, 15);
        p.w(0x0f, 0x80 | nf);
        p.w(0x08, 0x47);
        p.run(200);
        int c[2] = {}, prev[2] = {};
        double e[2] = {};
        const int n = 200000;
        for (int i = 0; i < n; i++)
        {
            p.step();
            const int v[2] = { p.d->out, p.r->out };
            for (int k = 0; k < 2; k++)
            {
                c[k] += (v[k] < 0) != (prev[k] < 0);
                prev[k] = v[k];
                e[k] += double(v[k]) * v[k];
            }
        }
        verbose("     NFRQ %2d: 符号の変わる回数 %d / %d、大きさの差 %+.2f dB\n", nf, c[0], c[1], 10 * std::log10(e[0] / e[1]));
        const double diff = std::fabs(double(c[0]) / c[1] - 1) * 100;
        if (diff > worst)
            worst = diff, at = nf;
        level = std::max(level, std::fabs(10 * std::log10(e[0] / e[1])));
    }
    // 並びは ymfm と違うので、数だけを見る。並びは nuked と song の組で見る
    judge("M11", "ノイズの符号が変わる回数", worst, 5, "%", worst > 5 ? "NFRQ %d" : "", at);
    judge("-", "ノイズの大きさ", level, 0.3, "dB");

}

void level()
{
    int m[2][2] = {};
    for (int all = 0; all < 2; all++)
    {
        Pair p;
        for (int c = 0; c < (all ? 8 : 1); c++)
        {
            p.w(0x28 + c, 0x4a);
            for (int o = all ? 0 : 24; o < 32; o += 8)
            {
                p.w(0x40 + o + c, 1); p.w(0x60 + o + c, 0); p.w(0x80 + o + c, 31); p.w(0xe0 + o + c, 15);
            }
            p.w(0x08, (all ? 0x78 : 0x40) | c);
        }
        for (int i = 0; i < 4000; i++)
        {
            p.step();
            m[all][0] = std::max(m[all][0], std::abs(p.d->out));
            m[all][1] = std::max(m[all][1], std::abs(p.r->out));
        }
    }
    judge("-", "正弦波 1 つの最大の大きさ", std::fabs(20 * std::log10(double(m[0][0]) / m[0][1])), 0.1, "dB", "%d / %d", m[0][0], m[0][1]);
    judge("M10", "全部を重ねたときの上限", std::fabs(20 * std::log10(double(m[1][0]) / m[1][1])), 0.1, "dB", "%d / %d", m[1][0], m[1][1]);
}

void csm()
{
    // 周期ごとに、鳴り始めの数と最初の鳴り始め、鳴っていた標本の数を数える
    double first = 0, count = 0, held = 0;
    for (int period : { 1024, 600, 40 })
    {
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        const int ta = 1024 - period;
        p.w(0x10, ta >> 2); p.w(0x11, ta & 3);
        p.w(0x14, 0x81);
        int n[2] = {}, f[2] = { -1, -1 }, loud[2] = {}, prev[2] = { 1023, 1023 };
        const int len = 10000;
        for (int i = 0; i < len; i++)
        {
            p.step();
            const int v[2] = { p.d->eg(), p.r->eg() };
            for (int s = 0; s < 2; s++)
            {
                if (v[s] < 32 && prev[s] >= 32)
                {
                    n[s]++;
                    if (f[s] < 0)
                        f[s] = i;
                }
                loud[s] += v[s] < 32;
                prev[s] = v[s];
            }
        }
        verbose("     CSM 周期 %d: 鳴り始め %d 回 / %d 回、最初 %d / %d 標本、鳴っていた割合 %.2f / %.2f\n",
                period, n[0], n[1], f[0], f[1], double(loud[0]) / len, double(loud[1]) / len);
        count = std::max(count, double(std::abs(n[0] - n[1])));
        first = std::max(first, double(std::abs(f[0] - f[1])));
        // 1 回ごとの長さは 1 標本まで見ない (envelope を参照)
        held = std::max(held, std::max(std::abs(loud[0] - loud[1]) - n[1], 0) * 100. / len);
    }
    judge("M13", "CSM の鳴り始めの回数", count, 0, "回");
    judge("M13", "CSM の最初の鳴り始め", first, 0, "標本");
    judge("M13", "CSM の鳴っている割合", held, 0, "ポイント");

    // CSM の間に書いた TL が、すぐ効くか
    double tl = 0;
    {
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        p.w(0x14, 0x80);
        p.on(); p.run(200);
        p.w(0x78, 0x20);
        p.run(20);
        double e[2] = {};
        for (int i = 0; i < 4000; i++)
        {
            p.step();
            e[0] += double(p.d->out) * p.d->out;
            e[1] += double(p.r->out) * p.r->out;
        }
        tl = std::fabs(10 * std::log10(e[0] / e[1]));
    }
    judge("M21", "CSM の間に書いた TL", tl, 0.1, "dB");
}

void testRegister()
{
    // 位相を 0 に戻し続けるビット (bit3)
    Pair p;
    p.voice(31, 0, 0, 15, 0, 0x4a);
    p.on(); p.run(200);
    p.w(gChip == ChipType::OPM ? 0x01 : 0x09, 0x08);
    p.run(8);
    int lo[2] = { 1 << 30, 1 << 30 }, hi[2] = { -(1 << 30), -(1 << 30) };
    for (int i = 0; i < 2000; i++)
    {
        p.step();
        const int v[2] = { p.d->out, p.r->out };
        for (int k = 0; k < 2; k++)
        {
            lo[k] = std::min(lo[k], v[k]);
            hi[k] = std::max(hi[k], v[k]);
        }
    }
    const int a = hi[0] - lo[0], b = hi[1] - lo[1];
    judge("M14", "テストレジスタの bit3 を立てた間の振れ幅", std::abs(a - b), 16, "", "%d / %d", a, b);
}

// ---------------------------------------------------------------------------
//  タイマー B。1 回目と 2 回目のあふれの間を測る。始動から 1 回目までは、分周器の位置で変わる
// ---------------------------------------------------------------------------
void timer()
{
    int worst = 0;
    for (int value : { 0xff, 0xf0, 0x80 })
    {
        Pair p;
        p.w(0x12, value); p.w(0x14, 0x2a);
        int first[2] = {}, second[2] = {};
        for (int i = 1; i < 20000 && !(second[0] && second[1]); i++)
        {
            p.step();
            for (int k = 0; k < 2; k++)
            {
                Side& s = k ? *p.r : *p.d;
                if (second[k] || !(s.status() & 2))
                    continue;
                (first[k] ? second[k] : first[k]) = i;
                s.write(0x14, 0x2a);
            }
        }
        verbose("     12h %02X: %d / %d サンプル\n", value, second[0] - first[0], second[1] - first[1]);
        worst = std::max(worst, std::abs((second[0] - first[0]) - (second[1] - first[1])));
    }
    judge("P4", "タイマー B の周期", worst, 0, "サンプル");
}

// ---------------------------------------------------------------------------
//  OPP と OPZ の TL の動き、OPP のテストレジスタの番地と塗り
// ---------------------------------------------------------------------------
void ramp()
{
    if (gChip == ChipType::OPM)
        return;
    int bad = 0, count = 0;
    for (uint32_t seed = 1; seed <= 20; seed++)
    {
        std::mt19937 rng(seed);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        Pair p;
        p.voice(31, 0, 0, 15, 0, 0x4a);
        for (int k = 0; k < 400; k++)
        {
            switch (below(6))
            {
            case 0: { const int v[] = { 0, 0, 1, 2, 5, 15, 40, 255 }; p.w(0x00, v[below(8)]); break; }
            case 1: p.w(0x01 + below(7), below(256)); break;        // ほかのチャンネルの速さ
            case 2: p.w(0x08, below(2) ? 0x40 : 0); break;
            default: p.w(0x78, (below(4) ? 0x80 : 0) | below(128)); break;
            }
            for (int i = below(below(4) ? 60 : 600); i >= 0; i--)
            {
                p.step();
                count++;
                bad += p.d->tl() != p.r->tl();
            }
        }
    }
    judge("P1", "TL の動き (1/8 段の値を 1 サンプルずつ)", bad, 0, "サンプル", "%d 個のうち", count);

    // 4 つのオペレータと 8 つのチャンネルが、それぞれの速さで動くか。正弦波の大きさで見る
    bad = count = 0;
    for (int c = 0; c < 8; c++) for (int s = 0; s < 4; s++)
    {
        Pair p;
        const int o = s * 8 + c;
        p.w(0x28 + c, 0x4a);
        for (int i = 0; i < 8; i++) p.w(i, 60 + i * 20);
        p.w(0x40 + o, 1); p.w(0x60 + o, 20); p.w(0x80 + o, 31); p.w(0xa0 + o, 0); p.w(0xc0 + o, 0);
        const int bit[2][4] = { { 1, 4, 2, 8 }, { 1, 2, 4, 8 } };       // OPZ の 08h は C1 と M2 が逆
        p.w(0x08, bit[gChip == ChipType::OPZ][s] << 3 | c);
        p.run(100);
        p.w(0x60 + o, 0x80 | (s & 1 ? 40 : 4));
        for (int i = 0; i < 20; i++)
        {
            int hi[2] = {};
            for (int j = 0; j < 400; j++)
            {
                p.step();
                hi[0] = std::max(hi[0], p.d->out);
                hi[1] = std::max(hi[1], p.r->out);
            }
            count++;
            const bool ng = std::abs(hi[0] - hi[1]) > hi[1] / 50 + 4;        // 1/8 段は 1.1%
            bad += ng;
            if (ng)
                verbose("     番地 %02X の %d 区間目: 大きさ %d / %d、TL %d / %d\n", 0x60 + o, i, hi[0], hi[1], p.d->tl(), p.r->tl());
        }
    }
    judge("P1", "TL の動きの、チャンネルとオペレータの割り当て", bad, 0, "区間", "%d のうち", count);

    if (gChip != ChipType::OPP)
        return;
    {
        // 01h は速さのレジスタ。LFO も位相も止まらない
        Pair p;
        p.voice(31, 0x80, 0, 15, 0, 0x4a);
        p.w(0x18, 0xe0); p.w(0x1b, 2); p.w(0x19, 0x7f); p.w(0x38, 0x03);
        p.on(); p.run(300);
        p.w(0x01, 0x0a);
        double worst = 0;
        for (int i = 0; i < 6000; i++)
        {
            const double a = p.d->phase(), b = p.r->phase();
            p.step();
            worst = std::max({ worst, std::fabs(p.d->amDb() - p.r->amDb()),
                               std::fabs(cycles(*p.d, a) - cycles(*p.r, b)) * 1000 });
        }
        judge("P2", "01h がテストレジスタでないこと (AM と位相)", worst, 2, "");
    }

    // 塗り。09h の bit4 で塗ったものと、同じ範囲に FFh を 1 つずつ書いたものが、同じ音になるか
    bad = count = 0;
    for (uint32_t seed = 1; seed <= 8; seed++)
    {
        std::mt19937 rng(seed);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        std::unique_ptr<Side> s[3] = { gMakeDut(), gMakeDut(), makeYmfm(gChip) };
        auto all = [&](int a, int v) { for (auto& x : s) x->write(a, v); };
        int recent[7] = {};         // ymfm の減衰量。ずれは envelope と同じ所まで許す
        auto run = [&](int n, bool compare) {
            while (n-- > 0)
            {
                for (auto& x : s) x->step();
                std::rotate(recent, recent + 1, recent + 7);
                recent[6] = s[2]->eg();
                const auto range = std::minmax_element(recent, recent + 7);
                count += compare;
                bad += compare && (s[0]->out != s[1]->out || s[0]->outRight != s[1]->outRight
                    || s[0]->tl() != s[2]->tl() || s[0]->eg() < *range.first - 16 || s[0]->eg() > *range.second + 16);
            }
        };
        for (int i = 0x60; i < 0x80; i++) all(i, 0x7f);
        for (int i = 0xe0; i < 0x100; i++) all(i, 0x0f);
        run(2000, false);
        for (int i = 0; i < 8; i++) all(i, below(8));
        for (int i = 0x20; i < 0x100; i++) all(i, (i & 0xe0) == 0x60 ? below(60) : (i & 0xe0) == 0x80 ? 31 : below(256));
        all(0x18, 0xc0 + below(64)); all(0x19, 0x80 | below(128)); all(0x19, below(128)); all(0x1b, below(3));
        all(0x0f, below(256)); all(0x12, 0xf0);
        for (int c = 0; c < 8; c++) all(0x08, 0x78 | c);
        run(below(300), false);

        s[0]->write(0x09, 0x10);
        s[2]->write(0x09, 0x10);
        for (int i = 0; i < 0x100; i++)
            if (i < 0x08 || i >= 0x20)
                s[1]->write(i, 0xff);
        for (int i = 0; i < 40; i++)
        {
            // 塗っている間の書き込みは残らない
            const int a = below(8 + 0xe0), addr = a < 8 ? a : a + 0x18, v = below(256);
            s[0]->write(addr, v); s[2]->write(addr, v);
            run(below(40), true);
        }
        s[0]->write(0x09, 0); s[2]->write(0x09, 0);
        run(3000, true);
        for (int i = 0; i < 60; i++)
        {
            const int a = below(8 + 0xe0), addr = a < 8 ? a : a + 0x18;
            all(addr, below(256));
            if (!below(4)) all(0x08, below(16) << 3 | below(8));
            run(below(100), true);
        }
    }
    judge("P3", "09h の bit4 の塗り (FFh を書いた音、ymfm の TL・減衰量と)", bad, 0, "サンプル", "%d 個のうち", count);
}

// ---------------------------------------------------------------------------
//  Nuked-OPM との比べ
// ---------------------------------------------------------------------------
#ifdef NUKED_OPM_H
// 番地とデータの組。番地が wait なら、データの数だけサンプルを進める
using Writes = std::vector<std::pair<int, int>>;
constexpr int wait = -1;
struct Stereo { std::vector<int> l, r; };

class NukedOpm
{
public:
    NukedOpm()
    {
        OPM_Reset(&m_chip, gChip == ChipType::OPP ? opm_flags_ym2164 : opm_flags_none);
        clock(32 * 64);
        for (int i = 0x60; i < 0x80; i++) write(i, 0x7f);
        for (int i = 0xe0; i < 0x100; i++) write(i, 0x0f);
        clock(32 * 2000);
    }
    // 番地とデータを書き、チップが取り込むまで進める。3 サンプルかかる
    void write(int addr, int data)
    {
        OPM_Write(&m_chip, 0, uint8_t(addr));
        clock(32);
        OPM_Write(&m_chip, 1, uint8_t(data));
        clock(64);
    }
    // 実チップでは、M1 の鍵だけが 1 サンプル遅れて届く。Nuked-OPM で遅れるのは CSM の鍵だけなので、
    // レジスタの鍵をここで遅らせる
    void clock(int n)
    {
        uint8_t sh1, sh2;
        while (n-- > 0)
        {
            uint8_t before[8];
            memcpy(before, m_chip.mode_kon, 8);
            OPM_Clock(&m_chip, m_out, &sh1, &sh2, nullptr);
            for (int i = 0; i < 8; i++)
            {
                // 最後に書いたチャンネルの鍵は、毎サンプル書き直される
                uint8_t& key = m_chip.mode_kon[i];
                if (key != before[i])
                {
                    m_key[i] = key;
                    if (!m_wait[i])
                        m_wait[i] = 33;
                }
                if (m_wait[i])
                    key = --m_wait[i] ? before[i] : m_key[i];
            }
        }
    }
    void address(int a) { OPM_Write(&m_chip, 0, uint8_t(a)); }
    void data(int d) { OPM_Write(&m_chip, 1, uint8_t(d)); }
    std::pair<int, int> lfo() const { return { m_chip.lfo_am_lock, m_chip.lfo_pm_lock }; }
    int eg() const { return m_chip.eg_level[24]; }      // チャンネル 1 の C2 の減衰量
    Stereo last() const { return { { m_out[0] }, { m_out[1] } }; }
    Stereo render(int samples)
    {
        Stereo s;
        for (int i = 0; i < samples; i++)
        {
            clock(32);
            s.l.push_back(m_out[0]);
            s.r.push_back(m_out[1]);
        }
        return s;
    }
private:
    opm_t m_chip;
    int32_t m_out[2] = {};
    uint8_t m_key[8] = {};
    int m_wait[8] = {};
};

// 食い違うサンプルの数。頭は、書き込みが効き始める位置のずれの分だけ捨てる
// 相手の音が無いときは、比べたことにならないので、全部違うことにする
int mismatch(const Stereo& ref, const Stereo& x, int* lag, int from = 40)
{
    const int n = int(ref.l.size()) - 40;
    int peak = 0;
    for (int i = from; i < n; i++)
        peak = std::max({ peak, std::abs(ref.l[i]), std::abs(ref.r[i]) });
    if (!peak || x.l.size() != ref.l.size())
        return std::max(n - from, 1);
    int best = 1 << 30;
    for (int l = -12; l <= 12; l++)
    {
        int bad = 0;
        for (int i = from; i < n && bad < best; i++)
            bad += x.l[i + l] != ref.l[i] || x.r[i + l] != ref.r[i];
        if (bad < best)
            best = bad, *lag = l;
    }
    return best;
}

// 最後の書き込み (キーオン) が、1 サンプルの中のどこに落ちるかで、4 つのオペレータが同じ
// サンプルに鳴り始めるかが変わる。落ちる所を変えて、いちばん合うものを取る
int compareNuked(const Writes& w, int samples, int stride = 8, Stereo* refOut = nullptr)
{
    std::unique_ptr<Side> d = gMakeDut();
    for (const auto& x : w)
    {
        if (x.first != wait)
            d->write(x.first, x.second);
        else for (int i = 0; i < x.second; i++)
            d->step();
    }
    Stereo x;
    for (int i = 0; i < samples; i++)
    {
        d->step();
        x.l.push_back(d->out);
        x.r.push_back(d->outRight);
    }
    int best = 1 << 30;
    for (int offset = 0; offset < 32 && best; offset += stride)
    {
        auto n = std::make_unique<NukedOpm>();
        for (size_t i = 0; i < w.size(); i++)
        {
            if (i + 1 == w.size())
                n->clock(offset);
            if (w[i].first != wait)
                n->write(w[i].first, w[i].second);
            else
                n->clock(32 * w[i].second);
        }
        n->clock(32 - offset);
        const Stereo ref = n->render(samples);
        int lag = 0;
        best = std::min(best, mismatch(ref, x, &lag));
        if (refOut)
            *refOut = ref;
    }
    return best;
}

void operators(Writes& w, int c, const int (&tl)[4], const int (&mul)[4])
{
    for (int s = 0; s < 4; s++)
    {
        const int o = s * 8 + c;
        w.push_back({ 0x40 + o, mul[s] }); w.push_back({ 0x60 + o, tl[s] }); w.push_back({ 0x80 + o, 31 });
        w.push_back({ 0xa0 + o, 0 }); w.push_back({ 0xc0 + o, 0 }); w.push_back({ 0xe0 + o, 0x0f });
    }
}

void nuked()
{
    int bad = 0, count = 0;
    std::string where;
    for (int fb : { 0, 3, 7 }) for (int alg = 0; alg < 8; alg++)
    {
        Writes w = { { 0x20, 0xc0 | fb << 3 | alg }, { 0x28, 0x3a }, { 0x30, 0 } };
        operators(w, 0, { 24, alg >= 5 ? 8 : 24, alg >= 4 ? 8 : 24, 8 }, { 1, 1, 2, 1 });
        w.push_back({ 0x08, 0x78 });
        const int n = compareNuked(w, 3000);
        count++;
        if (n)
            bad++, where = "ALG " + std::to_string(alg) + " FB " + std::to_string(fb);
    }
    judge("M12", "変調した音の波形 (Nuked-OPM と、左右とも 1 サンプルずつ)", bad, 0, "通り", "%d 通りのうち%s%s", count, bad ? "、最後は " : "", where.c_str());

    // 乱数で作った音色。LFO を 256 段のどこかまで進めてから、ほとんど動かない速さに落とし、
    // 揺れの掛かった音程と音量で鳴らし続ける
    bad = count = 0;
    std::mt19937 rng(5);
    auto below = [&](uint32_t n) { return int(rng() % n); };
    for (int k = 0; k < 120; k++)
    {
        const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
        Writes w = { { test, 2 }, { 0x1b, below(3) } };
        w.push_back({ 0x19, 0x80 | below(128) }); w.push_back({ 0x19, below(128) });
        // D0h は 32 サンプルで 1 段。段の真ん中で落とす
        w.push_back({ 0x18, 0xd0 }); w.push_back({ test, 0 });
        w.push_back({ wait, below(256) * 32 + 14 }); w.push_back({ 0x18, 0 });
        // KC の下位 2 ビットが 3 の、音名の無いコードは選ばない。下向きに揺らすと、チップは
        // どの音名にも無い音程を出す。fmgen はそれを写していない
        const int note = below(96), c = below(8);
        w.push_back({ 0x20 + c, (1 + below(3)) << 6 | below(64) }); w.push_back({ 0x28 + c, note + note / 3 });
        w.push_back({ 0x30 + c, below(64) << 2 }); w.push_back({ 0x38 + c, below(8) << 4 | below(4) });
        for (int o = c; o < 32; o += 8)
        {
            w.push_back({ 0x40 + o, below(128) }); w.push_back({ 0x60 + o, below(50) });
            w.push_back({ 0x80 + o, below(4) << 6 | 31 }); w.push_back({ 0xa0 + o, below(4) ? 0 : 0x80 });
            w.push_back({ 0xc0 + o, below(4) << 6 }); w.push_back({ 0xe0 + o, 0x0f });
        }
        w.push_back({ 0x08, 0x78 | c });
        const int n = compareNuked(w, 1500);
        count++;
        if (n)
        {
            bad++;
            std::string line;
            for (const auto& x : w)
            {
                char t[16];
                snprintf(t, sizeof(t), " %02X=%02X", x.first, x.second);
                line += t;
            }
            verbose("     食い違い %d サンプル:%s\n", n, line.c_str());
        }
    }
    judge("M12", "乱数で作った音色 (Nuked-OPM と、左右とも 1 サンプルずつ)", bad, 0, "通り", "%d 通りのうち", count);

    // 音域の端。矩形波で、上と下に大きく揺らす
    bad = count = 0;
    for (int kc : { 0x00, 0x02, 0x08, 0x12, 0x6c, 0x7a, 0x7e }) for (int half : { 0, 128 }) for (int pmd : { 50, 127 })
    {
        const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
        Writes w = { { test, 2 }, { 0x1b, 1 }, { 0x19, 0x80 | pmd }, { 0x19, 0 }, { 0x18, 0xd0 }, { test, 0 },
            { wait, half * 32 + 14 }, { 0x18, 0 }, { 0x20, 0xc7 }, { 0x28, kc }, { 0x30, 0xa0 }, { 0x38, 0x70 } };
        operators(w, 0, { 20, 20, 20, 20 }, { 0x3f, 0x7f, 0x18, 0x01 });
        for (int s = 0; s < 4; s++) w.push_back({ 0xc0 + s * 8, s << 6 });
        w.push_back({ 0x08, 0x78 });
        const int n = compareNuked(w, 1500);
        count++;
        if (n)
        {
            bad++;
            verbose("     音域の端 KC %02X %s PMD %d: %d サンプル\n", kc, half ? "下" : "上", pmd, n);
        }
    }
    judge("M1", "音域の端での PM の頭打ちと DT2・DT1 (Nuked-OPM と)", bad, 0, "通り", "%d 通りのうち", count);

    // KSR も、揺れを足した後の音程で決まる。大きく揺らして止め、減衰にかかる時間を比べる
    {
        const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
        double worst = 0;
        for (int kc : { 0x24, 0x3a, 0x5c }) for (int half : { 0, 128 }) for (int ks = 0; ks < 4; ks++)
        {
            const Writes w = { { test, 2 }, { 0x1b, 1 }, { 0x19, 0xff }, { 0x19, 0 }, { 0x18, 0xd0 }, { test, 0 },
                { wait, half * 32 + 14 }, { 0x18, 0 }, { 0x20, 0xc7 }, { 0x28, kc }, { 0x30, 0 }, { 0x38, 0x70 },
                { 0x58, 1 }, { 0x78, 0 }, { 0x98, ks << 6 | 31 }, { 0xb8, 16 }, { 0xd8, 0 }, { 0xf8, 0xff }, { 0x08, 0x40 } };
            std::unique_ptr<Side> d = gMakeDut();
            auto n = std::make_unique<NukedOpm>();
            for (const auto& x : w)
            {
                if (x.first != wait)
                    d->write(x.first, x.second), n->write(x.first, x.second);
                else for (int i = 0; i < x.second; i++)
                    d->step(), n->clock(32);
            }
            int time[2] = {};
            for (int i = 0; i < 60000 && !(time[0] && time[1]); i++)
            {
                d->step(); n->clock(32);
                if (!time[0] && d->eg() >= 200) time[0] = i;
                if (!time[1] && n->eg() >= 200) time[1] = i;
            }
            verbose("     KC %02X %s KS %d: 減衰 %d / %d サンプル\n", kc, half ? "下" : "上", ks, time[0], time[1]);
            worst = std::max(worst, std::fabs(double(time[0]) / time[1] - 1) * 100);
        }
        judge("M1", "揺らした音の KSR (Nuked-OPM と)", worst, 3, "%");
    }

    // 8 音を最大で重ねる。テストレジスタで位相を 0 に止めて鳴らし、いっしょに放す
    {
        const int hold = gChip == ChipType::OPM ? 0x01 : 0x09;
        Writes w;
        for (int c = 0; c < 8; c++)
        {
            w.push_back({ 0x20 + c, 0xc7 - c % 4 }); w.push_back({ 0x28 + c, 0x3a + c / 4 });
            operators(w, c, { 0, 0, 0, 0 }, { 1, 1, 1, 1 });
        }
        w.push_back({ hold, 8 });
        for (int c = 0; c < 8; c++) w.push_back({ 0x08, 0x78 | c });
        w.push_back({ hold, 0 });
        Stereo ref;
        const int n = compareNuked(w, 3000, 1, &ref);
        judge("M10", "8 音を最大で重ねた波形 (Nuked-OPM と)", n, 0, "サンプル", "最大 %d 最小 %d",
              *std::max_element(ref.r.begin(), ref.r.end()), *std::min_element(ref.r.begin(), ref.r.end()));
    }

    // LFO のノイズ波形。AM と PM は同じ乱数から作るので、その組はのこぎり波の 256 通りのどれかになる。
    // Nuked-OPM は AM と PM を別の時刻に計算するので、新しい乱数に替わった後の 16 サンプルは見ない
    {
        const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
        const Writes common = { { test, 2 }, { 0x19, 0xff }, { 0x19, 0x7f }, { 0x18, 0xb0 }, { test, 0 }, { 0x20, 0xc7 },
            { 0x28, 0x4a }, { 0x30, 0 }, { 0x38, 0x51 }, { 0x58, 1 }, { 0x78, 0 }, { 0x98, 31 }, { 0xb8, 0x80 }, { 0xd8, 0 },
            { 0xf8, 15 }, { 0x08, 0x40 } };
        std::set<std::pair<int, int>> saw[2];
        int miss[2] = {}, total[2] = {};
        for (int wf : { 0, 3 })
        {
            std::unique_ptr<Side> d = gMakeDut();
            auto n = std::make_unique<NukedOpm>();
            d->write(0x1b, wf); n->write(0x1b, wf);
            for (const auto& x : common) d->write(x.first, x.second), n->write(x.first, x.second);
            std::pair<int, int> last[2];
            int age[2] = {};
            for (int i = 0; i < 128 * 300; i++)
            {
                const double before = d->phase();
                d->step(); n->clock(32);
                const std::pair<int, int> now[2] = { { int(std::lround(d->amDb() * 1000)), int(std::lround(cycles(*d, before) * (1 << 20))) }, n->lfo() };
                for (int k = 0; k < 2; k++)
                {
                    age[k] = now[k] == last[k] ? age[k] + 1 : 0;
                    last[k] = now[k];
                    if (age[k] < 16)
                        continue;
                    if (wf == 0)
                        saw[k].insert(now[k]);
                    else
                        total[k]++, miss[k] += !saw[k].count(now[k]);
                }
            }
        }
        verbose("     LFO のノイズ: のこぎり波の組 %zu / %zu、外れ %d / %d (%d / %d サンプルのうち)\n",
                saw[0].size(), saw[1].size(), miss[0], miss[1], total[0], total[1]);
        judge("M16", "LFO のノイズ波形の、AM と PM の組", miss[0] + miss[1], 0, "サンプル", "%d 個のうち", total[0] + total[1]);
    }

    // ノイズの音は、大きさごとに正負の 2 つの値しか取らない。並びは乱数器の始まりで変わるので、
    // 値だけを比べる。LFO を止めて、AMD で減衰量を 1 つずつ変える
    bad = count = 0;
    for (int tl : { 0, 1, 40, 100, 126, 127 }) for (int amd : { 0, 1, 2, 3, 4, 5, 6, 7, 8, 20, 127 }) for (int ams : { 1, 3 })
    {
        const Writes w = { { gChip == ChipType::OPM ? 0x01 : 0x09, 2 }, { 0x1b, 1 }, { 0x19, amd }, { 0x3f, ams },
            { 0x27, 0xc7 }, { 0x2f, 0x4a }, { 0x5f, 1 }, { 0x7f, tl }, { 0x9f, 31 }, { 0xbf, 0x80 }, { 0xdf, 0 }, { 0xff, 15 },
            { 0x0f, 0x80 | 31 }, { 0x08, 0x47 } };
        std::set<int> value[2];
        std::unique_ptr<Side> d = gMakeDut();
        for (const auto& x : w) d->write(x.first, x.second);
        for (int i = 0; i < 400; i++) { d->step(); if (i >= 100) value[0].insert(d->out); }
        auto n = std::make_unique<NukedOpm>();
        for (const auto& x : w) n->write(x.first, x.second);
        const Stereo ref = n->render(400);
        value[1].insert(ref.l.begin() + 100, ref.l.end());
        count++;
        if (value[0] != value[1])
        {
            bad++;
            verbose("     ノイズ TL %d AMD %d AMS %d: %d〜%d / %d〜%d\n", tl, amd, ams,
                    *value[0].begin(), *value[0].rbegin(), *value[1].begin(), *value[1].rbegin());
        }
    }
    judge("M22", "ノイズの値 (Nuked-OPM と)", bad, 0, "通り", "%d 通りのうち", count);
}

// 同じ時刻に同じ書き込みをする 2 つ。書き込みは 1 件 4 サンプルで、2 サンプル目に取り込む
struct NukedPair
{
    std::unique_ptr<Side> d = gMakeDut();
    std::unique_ptr<NukedOpm> n = std::make_unique<NukedOpm>();
    std::vector<int> eg[2];         // チャンネル 1 の C2 の減衰量
    Stereo out[2];
    std::vector<std::pair<size_t, std::string>> done;   // 書いた時刻と中身
    int dt2 = 0;

    // エンベロープと LFO の時計の位置を、リセットの後の Nuked-OPM に合わせておく
    NukedPair()
    {
        for (int i = 0x60; i < 0x80; i++) d->write(i, 0x7f);
        for (int i = 0xe0; i < 0x100; i++) d->write(i, 0x0f);
        for (int i = 0; i < 64 + 64 * 3 + 2000 - 2; i++) d->step();
        d->advanceLfo(3);
    }
    void run(int k)
    {
        for (; k > 0; k--)
        {
            d->step(); eg[0].push_back(d->eg());
            n->clock(32); eg[1].push_back(n->eg());
            out[0].l.push_back(d->out); out[0].r.push_back(d->outRight);
            const Stereo s = n->last();
            out[1].l.push_back(s.l[0]); out[1].r.push_back(s.r[0]);
        }
    }
    void w(int a, int v)
    {
        n->address(a);
        put(0, a, v);
        char t[16];
        snprintf(t, sizeof(t), ":%02X=%02X", a, v);
        done.push_back({ eg[0].size(), t });
        n->data(v);
        for (int i = 1; i < 4; i++)
            put(i, a, v);
    }
    // 効き始めるまでの時間は、チップではレジスタごとに違う。fmgen はどれも次のサンプルで効くので、
    // 書く時刻をずらす
    void put(int at, int a, int v)
    {
        int when = 0;
        if (a == 0x08)
            when = 2;
        else if (a == 0x14)
            when = 1;
        else if (a >= 0x40)
            when = gChip == ChipType::OPM;
        // OPP の DT2 は、同じ番地の D2R より 1 サンプル遅い
        if (gChip == ChipType::OPP && a == 0xd8)
        {
            if (at == 0)
                d->write(a, (v & 0x3f) | (dt2 & 0xc0));
            dt2 = v;
            when = 1;
        }
        if (at == when)
            d->write(a, v);
        run(1);
    }
    // at には、最初に食い違った所の説明が入る
    int bad(std::string* at = nullptr) const
    {
        int best = 1 << 30;
        for (int lag = -4; lag <= 4; lag++)
        {
            int b = 0;
            size_t first = 0;
            for (size_t i = 4; i + 4 < eg[0].size(); i++)
                if (eg[0][i + lag] != eg[1][i] && !b++)
                    first = i;
            if (b >= best)
                continue;
            best = b;
            if (!b || !at)
                continue;
            *at = "減衰量";
            for (size_t i = std::max<size_t>(first, 8) - 4; i < std::min(first + 8, eg[1].size() - 4); i++)
                *at += " " + std::to_string(eg[0][i + lag]) + "/" + std::to_string(eg[1][i]);
            *at += "、そこまでの書き込み";
            for (const auto& x : done)
                if (x.first <= first + 4 && x.first + 300 > first)
                    *at += " " + std::to_string(int(first) - int(x.first)) + x.second;
        }
        return best;
    }
};

// 乱数で鳴らし、離し、鳴っている途中で値を変えて、減衰量を 1 サンプルずつ比べる。
// 遅い速さと、D1L を通り過ぎた所への書き換えは、実チップでも Nuked-OPM の側になる
void nukedEnvelope()
{
    auto play = [](uint32_t seed, int steps, bool csm) {
        std::mt19937 rng(seed);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        NukedPair p;
        auto set = [&](int a, int v) { p.w(a, v); };
        set(0x20, 0xc7); set(0x28, 0x4a); set(0x58, 1); set(0x78, 0); set(0x98, 0x54); set(0xb8, 10); set(0xd8, 8); set(0xf8, 0x88);
        for (int k = 0; k < steps; k++)
        {
            for (int i = below(4); i > 0; i--)
            {
                switch (below(6))
                {
                case 0: set(0x98, below(4) << 6 | below(32)); break;
                case 1: set(0xb8, below(32)); break;
                case 2: set(0xd8, below(4) << 6 | below(32)); break;
                case 3: set(0xf8, below(256)); break;
                case 4: set(0x28, below(128)); break;
                case 5: set(0x78, below(128)); break;
                }
            }
            if (below(3))
                set(0x08, below(2) ? 0x40 : 0x00);
            if (csm && !below(3))
            {
                set(0x14, 0);
                set(0x10, 0xc0 + below(64)); set(0x11, below(4));
                set(0x14, (below(4) ? 0x80 : 0) | 0x15);
            }
            p.run(below(8) ? below(60) : below(3000));
        }
        return p;
    };
    auto slow = [](int rate) {
        NukedPair p;
        const int odd = rate & 1;
        p.w(0x20, 0xc7); p.w(0x28, odd ? 0x04 : 0x00); p.w(0x58, 1); p.w(0x78, 0); p.w(0x98, (odd ? 0xc0 : 0) | 31);
        p.w(0xb8, rate / 2); p.w(0xd8, 0); p.w(0xf8, 0xff); p.w(0x08, 0x40);
        p.run(2048 * 3 * (rate < 4 ? 20 : 12));
        return p;
    };
    for (bool csm : { false, true })
    {
        int bad = 0, songs = 0;
        size_t total = 0;
        for (uint32_t seed = 1; seed <= 16; seed++)
        {
            std::string at;
            const NukedPair p = play(seed, 120, csm);
            const int b = p.bad(&at);
            total += p.eg[0].size();
            bad += b;
            songs += b != 0;
            if (b)
                verbose("     エンベロープ 種 %u: %d / %zu サンプル、%s\n", seed, b, p.eg[0].size(), at.c_str());
        }
        // CSM の鍵と、レジスタの鍵かタイマーの書き込みが同じサンプルに重なると、fmgen は鳴らし直す。
        // チップは重なりを 1 つの鍵として見る
        judge(csm ? "M13" : "M19", csm ? "CSM を混ぜたエンベロープの軌跡 (Nuked-OPM と)" : "エンベロープの軌跡 (乱数の書き込み、Nuked-OPM と)",
              bad * 100. / total, csm ? 0.5 : 0, "%", "%zu サンプルのうち %d、%d 曲", total, bad, songs);
    }

    // 遅い減衰。減衰量が 1 増えるごとの間隔の列が、一巡 (8 回の時計で 4〜7 増える) を越えて続くか
    double worst = 0;
    int at = 0;
    for (int rate = 2; rate < 8; rate++)
    {
        const NukedPair p = slow(rate);
        const double b = p.bad();
        verbose("     遅い減衰 速さ %d: 減衰量 %d / %d、食い違い %.0f\n", rate, p.eg[0].back(), p.eg[1].back(), b);
        if (b > worst)
            worst = b, at = rate;
    }
    judge("M7", "遅い減衰 (速さ 2〜7、Nuked-OPM と)", worst, 0, "サンプル", worst ? "速さ %d" : "", at);

    // D1L を、通り過ぎた所と、まだ先に書き換える
    worst = 0;
    for (int d1l : { 0, 1, 2, 3, 9, 15 })
    {
        NukedPair p;
        p.w(0x20, 0xc7); p.w(0x28, 0x4a); p.w(0x58, 1); p.w(0x78, 0); p.w(0x98, 31); p.w(0xb8, 20); p.w(0xd8, 0); p.w(0xf8, 0xff);
        p.w(0x08, 0x40); p.run(1700);
        const int before = p.eg[0].back();
        p.w(0xf8, d1l << 4 | 15); p.run(6000);
        verbose("     D1L %d に書き換え: 減衰量 %d → %d / %d\n", d1l, before, p.eg[0].back(), p.eg[1].back());
        worst = std::max(worst, double(p.bad()));
    }
    judge("M27", "減衰の途中の D1L の書き換え (Nuked-OPM と)", worst, 0, "サンプル");
}

// ノイズの並び
void nukedNoise()
{
    int bad = 0;
    for (int nf = 0; nf < 32; nf++)
    {
        NukedPair p;
        for (const auto& x : Writes{ { 0x27, 0xc7 }, { 0x2f, 0x4a }, { 0x5f, 1 }, { 0x7f, 0 }, { 0x9f, 31 }, { 0xbf, 0 }, { 0xdf, 0 }, { 0xff, 15 }, { 0x08, 0x47 } })
            p.w(x.first, x.second);
        // 書き込みは 1 サンプルの途中で効く。乱数器の数えの境に当たらないように、時刻をずらす
        p.run(nf == 21);
        p.w(0x0f, 0x80 | nf);
        const int from = int(p.eg[0].size());
        p.run(3000);
        int lag = 0;
        const int n = mismatch(p.out[1], p.out[0], &lag, from);
        verbose("     NFRQ %d: 食い違い %d (ずれ %d)\n", nf, n, lag);
        bad += n;
    }
    judge("M11", "ノイズの並び (Nuked-OPM と)", bad, 0, "サンプル");

    // 離した後の消え方。大きさが 0 になる所まで見る
    bad = 0;
    for (int tl : { 0, 1, 23, 77 }) for (int rr : { 8, 10, 12 }) for (int am : { 0, 1 })
    {
        NukedPair p;
        for (const auto& x : Writes{ { gChip == ChipType::OPM ? 1 : 9, 2 }, { 0x1b, 1 }, { 0x19, 0x41 }, { 0x3f, 3 }, { 0x27, 0xc7 }, { 0x2f, 0x01 },
                                     { 0x5f, 1 }, { 0x7f, tl }, { 0x9f, 31 }, { 0xbf, am << 7 }, { 0xdf, 0 }, { 0xff, rr }, { 0x0f, 0x80 | 30 }, { 0x08, 0x47 } })
            p.w(x.first, x.second);
        const int from = int(p.eg[0].size());
        p.run(100); p.w(0x08, 0x07); p.run(8000);
        int lag = 0;
        const int n = mismatch(p.out[1], p.out[0], &lag, from);
        if (n)
        {
            int i = from;
            while (p.out[0].l[i + lag] == p.out[1].l[i]) i++;
            verbose("     ノイズの消え方 TL %d RR %d AM %d: 食い違い %d (ずれ %d)、最初 %d: %d / %d、減衰量 %d\n",
                    tl, rr, am, n, lag, i - from, p.out[0].l[i + lag], p.out[1].l[i], p.eg[1][i]);
        }
        bad += n;
    }
    judge("M22", "ノイズの消え方 (Nuked-OPM と)", bad, 0, "サンプル");
}

// 全部の機能を混ぜた乱数の曲。LFO もノイズも動かしたまま、8 音を鳴らし続ける。
// LFO のノイズ波形は入れない。乱数が替わる瞬間に、Nuked-OPM の PM が最大 2/127 だけずれ、
// 位相の差として残る (M16)
void nukedSong()
{
    const int test = gChip == ChipType::OPM ? 0x01 : 0x09;
    int bad = 0;
    const int count = 48;
    for (int k = 0; k < count; k++)
    {
        std::mt19937 rng(k + 1);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        NukedPair p;
        // LFO は 8 サンプルの枠で動く。枠の頭に揃えて書く
        auto w = [&](int a, int v) { p.run((1 - int(p.eg[0].size())) & 7); p.w(a, v); };
        w(test, 2);
        w(0x18, 0xa0 + below(0x50)); w(0x19, 0x80 | below(128)); w(0x19, below(128)); w(0x1b, below(3));
        w(0x0f, (k & 1 ? 0x80 : 0) | below(32));
        w(test, 0);
        for (int c = 0; c < 8; c++)
        {
            p.w(0x20 + c, below(256)); p.w(0x28 + c, below(128)); p.w(0x30 + c, below(64) << 2);
            p.w(0x38 + c, below(8) << 4 | below(4));
        }
        for (int o = 0; o < 32; o++)
        {
            p.w(0x40 + o, below(128)); p.w(0x60 + o, below(50)); p.w(0x80 + o, below(4) << 6 | (12 + below(20)));
            p.w(0xa0 + o, (below(2) << 7) | below(24)); p.w(0xc0 + o, below(4) << 6 | below(20)); p.w(0xe0 + o, below(256));
        }
        const int start = int(p.eg[0].size());
        for (int i = 0; i < 40; i++)
        {
            const int c = below(8);
            p.w(0x08, (i < 8 ? 0x78 | i : below(3) ? 0x78 | c : below(16) << 3 | c));
            p.run(below(below(3) ? 60 : 900));
            if (!below(3))
                p.w(0x08, c);
        }
        p.run(400);
        // ノイズの有効と無効は、fmgen では 1 サンプル遅れて効く。準備の書き込みの間は見ない
        int lag = 0;
        const int n = mismatch(p.out[1], p.out[0], &lag, start);
        verbose("     曲 %d: 食い違い %d / %zu サンプル (ずれ %d)\n", k + 1, n, p.out[0].l.size(), lag);
        bad += n != 0;
        if (n && gVerbose)
        {
            size_t at = start;
            while (at < p.out[1].l.size() - 12 && p.out[0].l[at + lag] == p.out[1].l[at] && p.out[0].r[at + lag] == p.out[1].r[at]) at++;
            printf("       最初 %zu:", at);
            for (size_t i = at; i < at + 6; i++) printf(" %d,%d/%d,%d", p.out[0].l[i + lag], p.out[0].r[i + lag], p.out[1].l[i], p.out[1].r[i]);
            printf("\n      ");
            for (const auto& x : p.done) if (x.first < at + 8) printf(" %d%s", int(at) - int(x.first), x.second.c_str());
            printf("\n");
        }
    }
    judge("-", "乱数の曲 (Nuked-OPM と、左右とも 1 サンプルずつ)", bad, 0, "曲", "%d 曲のうち", count);
}
#else
void nuked()
{
    printf("-- Nuked-OPM が無いので、nuked の組を省いた\n");
}
void nukedEnvelope() {}
void nukedSong() {}
void nukedNoise() {}
#endif

bool parseChip(const std::string& s, ChipType& t)
{
    for (int i = 0; i < 3; i++)
        if (s == kNames[i])
        {
            t = ChipType(i);
            return true;
        }
    return false;
}

int usage()
{
    fprintf(stderr, "usage: opm_cmp <OPM|OPP|OPZ> [--dut <fmgen|ymfm:OPM|ymfm:OPP|ymfm:OPZ>]\n"
                    "               [--only <pitch|eg|lfo|noise|level|csm|test|timer|ramp|nuked|trace|song>] [-v]\n");
    return 2;
}

}  // namespace

int main(int argc, char** argv)
{
    Console console;
    std::string dut = "fmgen", only;
    if (argc < 2 || !parseChip(argv[1], gChip))
        return usage();
    for (int i = 2; i < argc; i++)
    {
        const std::string a = argv[i];
        if (a == "-v")
            gVerbose = true;
        else if (a == "--dut" && i + 1 < argc)
            dut = argv[++i];
        else if (a == "--only" && i + 1 < argc)
            only = argv[++i];
        else
            return usage();
    }
    ChipType other;
    if (dut == "fmgen")
        gMakeDut = [] { return makeFmgen(gChip); };
    else if (dut.compare(0, 5, "ymfm:") == 0 && parseChip(dut.substr(5), other))
        gMakeDut = [other] { return makeYmfm(other); };
    else
        return usage();
    if (!gMakeDut())
    {
        fprintf(stderr, "fmgen に %s がまだ無い\n", kNames[int(gChip)]);
        return 2;
    }

    if (gVerbose)
        setvbuf(stdout, nullptr, _IONBF, 0);
    printf("%s と ymfm の %s (値は「比べられる側 / ymfm」の順)\n", dut.c_str(), kNames[int(gChip)]);
    const std::pair<const char*, std::vector<void (*)()>> groups[] = {
        { "pitch", { pitch, ksr } },
        { "eg", { envelope, rekey } },
        { "lfo", { lfo } },
        { "noise", { noise } },
        { "level", { level } },
        { "csm", { csm } },
        { "test", { testRegister } },
        { "timer", { timer } },
        { "ramp", { ramp } },
        { "nuked", { nuked, nukedNoise } },
        { "trace", { nukedEnvelope } },
        { "song", { nukedSong } },
    };
    for (const auto& g : groups)
        // Nuked-OPM には OPZ が無い。ymfm の OPZ は、エンベロープと LFO が実チップと違う
        if (gChip == ChipType::OPZ && !strstr("pitch test timer ramp", g.first) && (only.empty() || strstr("nuked trace song", g.first)))
            continue;
        else if (only.empty() ? !strstr("nuked trace song", g.first) || dut == "fmgen" : only == g.first)
            for (auto f : g.second)
                f();
    if (!gItems)
        return usage();
    printf("%d 項目のうち、違い %d\n", gItems, gNg);
    return gNg ? 1 : 0;
}
