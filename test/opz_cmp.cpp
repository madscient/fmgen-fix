// fmgen の OPZ を、YM2414-LLE (ダイショットから起こした模型) と 1 サンプルずつ比べる。
//
//   opz_cmp [--only <組>] [-v]
//
// 両方に同じ書き込みをし、32 個のオペレータの 16 ビットの出力と、左右の DAC の出力を全部比べる。
// 組は wave、alg、pitch、env、slow、song、lfo、rate、key。-v は、食い違った設定と、その頭の値も出す。
// 違いが無ければ終了コード 0、あれば 1。
//
// 模型の 08h の bit4 と bit5 は実チップと逆なので、模型には入れ替えて書く。模型の TL の動き
// (60h〜7Fh の bit7) は目標で止まらず、実チップと違うので、ここでは使わない (opm_cmp の ramp で見る)。
// どちらも ymfm-fix の doc/fork/plan.md §1.2 の E6 と E8。
#include <algorithm>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <random>
#include <string>
#include <utility>
#include <vector>

#include "console.h"

#include "types.h"
#include "fmgen.h"
#include "opz.h"

extern "C" {
#include "opz_lle.h"
}

namespace {

// 番地とデータの組。番地が wait なら、データの数だけサンプルを進める
using Writes = std::vector<std::pair<int, int>>;
constexpr int wait = -1;
constexpr int WRITE_SAMPLES = 4;        // 1 件の書き込みにかけるサンプルの数

bool gVerbose = false;
int gItems = 0, gNg = 0;

struct Trace
{
    std::vector<int> op[32];            // M1・M2・C1・C2 の順に、それぞれチャンネル 1 から
    std::vector<int> left, right;
};

class Lle
{
public:
    Lle() : m_chip(static_cast<ym2414_t*>(calloc(1, sizeof(ym2414_t))), free)
    {
        m_chip->input.n_cs = m_chip->input.n_wr = m_chip->input.n_rd = 1;
        m_chip->input.n_ic = 0;
        clock(4096, nullptr);
        m_chip->input.n_ic = 1;
        m_total = 0;
    }
    void write(int addr, int data, Trace& t)
    {
        bus(0, addr, t);
        bus(1, data, t);
        clock(64 * WRITE_SAMPLES - 48, &t);
    }
    void run(int samples, Trace& t) { clock(64 * samples, &t); }

private:
    void bus(int a0, int d, Trace& t)
    {
        m_chip->input.a0 = a0;
        m_chip->input.data = d;
        m_chip->input.n_cs = m_chip->input.n_wr = 0;
        clock(8, &t);
        m_chip->input.n_cs = m_chip->input.n_wr = 1;
        clock(16, &t);
    }
    void clock(int n, Trace* t)
    {
        while (n-- > 0)
        {
            for (int half = 0; half < 2; half++)
            {
                OPZLLE_Clock(m_chip.get(), half);
                if (m_chip->o_sy && !m_sy)
                    m_bits = m_bits << 1 | (m_chip->o_so & 1);
                const int sh1 = m_chip->o_sh1, sh2 = !m_chip->o_sh2_pull;
                if (!sh1 && m_sh1) m_right = decode(m_bits);
                if (!sh2 && m_sh2) m_left = decode(m_bits);
                m_sy = m_chip->o_sy;
                m_sh1 = sh1;
                m_sh2 = sh2;
            }
            m_total++;
            if (!t)
                continue;
            // オペレータの出力は、64 クロックの 32 番目から、2 クロックに 1 つずつ出る
            if (m_total >= 32 && (m_total & 1) == 0)
                t->op[(m_total - 32) % 64 / 2].push_back(int16_t(m_chip->op_value[9]));
            if (m_total % 64 == 0)
            {
                t->left.push_back(m_left);
                t->right.push_back(m_right);
            }
        }
    }
    // YM3012 に送る 13 ビット。仮数 10 ビット、指数 3 ビット
    static int decode(uint32_t w)
    {
        const int e = (w >> 2 & 1) | (w >> 1 & 1) << 1 | (w & 1) << 2;
        int m = 0;
        for (int i = 0; i < 10; i++)
            m |= (w >> (12 - i) & 1) << i;
        return ((m - 512) << e) >> 1;
    }

    std::unique_ptr<ym2414_t, void (*)(void*)> m_chip;
    int64_t m_total = 0;
    uint32_t m_bits = 0;
    int m_sy = 0, m_sh1 = 0, m_sh2 = 0, m_left = 0, m_right = 0;
};

class Fmgen
{
public:
    Fmgen()
    {
        m_chip.Init(4000000, 62500);
        // リセットの後の LFO の位置を、模型に合わせる
        m_chip.noise_.Clock();
        for (auto& l : m_chip.lfo_) l.Clock(m_chip.noise_, false);
    }
    void write(int addr, int data, Trace& t)
    {
        m_chip.SetReg(addr, data);
        run(WRITE_SAMPLES, t);
    }
    void run(int samples, Trace& t)
    {
        while (samples-- > 0)
        {
            FM::Sample b[2] = { 0, 0 };
            m_chip.Mix(b, 1);
            for (int i = 0; i < 32; i++)
                t.op[i].push_back(m_chip.ch_[i & 7].op[i >> 3].Out());
            t.left.push_back(b[0]);
            t.right.push_back(b[1]);
        }
    }

private:
    FM::OPZ m_chip;
};

// 食い違うサンプルの数を、オペレータごとと、左右の出力について数える
struct Result
{
    int op[32] = {};
    int out = 0;
    bool same() const { return !out && std::all_of(op, op + 32, [](int n) { return n == 0; }); }
};

// 最初の鍵から skip サンプルの後を比べる
Result compare(const Writes& w, int samples, int skip = 4)
{
    Trace r, d;
    Lle lle;
    Fmgen fmgen;
    size_t start = 0;
    int reg38[8] = {};
    for (const auto& x : w)
    {
        // 模型の 38h の bit2 (AM に使う LFO) は、1 つ次のチャンネルに効く。実チップは自分に効くので、
        // 模型には 1 つ前のチャンネルの分として書く
        if ((x.first & ~7) == 0x38)
        {
            const int c = x.first & 7, before = (c + 7) & 7;
            reg38[c] = x.second;
            lle.write(x.first, (x.second & ~4) | (reg38[(c + 1) & 7] & 4), r);
            lle.write(0x38 + before, (reg38[before] & ~4) | (x.second & 4), r);
            fmgen.write(x.first, x.second, d);
            fmgen.run(WRITE_SAMPLES, d);
            continue;
        }
        if (x.first == wait)
        {
            lle.run(x.second, r);
            fmgen.run(x.second, d);
            continue;
        }
        int v = x.second;
        if (x.first == 0x08)
        {
            v = (v & 0xcf) | (v & 0x10) << 1 | (v & 0x20) >> 1;
            if (!start)
                start = d.left.size();
        }
        lle.write(x.first, v, r);
        fmgen.write(x.first, x.second, d);
    }
    lle.run(samples, r);
    fmgen.run(samples, d);

    // 模型は、書き込みが効くまでの分だけ遅れる。オペレータで 1、DAC で 3 サンプル。DAC は、その分だけ
    // 後から比べる
    Result out;
    const size_t end = d.left.size() - 8;
    // 和が 16 ビットを越えたとき、模型は頭打ちにせず、符号と下の桁だけを残す。実チップは頭打ちに
    // なるので、そのサンプルは見ない
    auto differ = [](int dut, int ref) { return dut != ref && dut != 32704 && dut != -32768; };
    for (size_t i = start + skip; i < end; i++)
    {
        for (int s = 0; s < 32; s++)
            out.op[s] += d.op[s][i - 1] != r.op[s][i];
        if (i >= start + skip + 3)
            out.out += differ(d.left[i - 3], r.left[i]) || differ(d.right[i - 3], r.right[i]);
    }
    if (gVerbose && !out.same())
    {
        int shown = 0;
        for (size_t i = start + skip + 3; i < end && shown < 6; i++)
            if (differ(d.left[i - 3], r.left[i]) || differ(d.right[i - 3], r.right[i]))
                printf("%s%d,%d/%d,%d", shown++ ? " " : "     左右 ", d.left[i - 3], d.right[i - 3], r.left[i], r.right[i]);
        printf("  (%d サンプル)\n", out.out);
        for (int s = 0; s < 32; s++)
        {
            if (!out.op[s])
                continue;
            static const char* const name[] = { "M1", "M2", "C1", "C2" };
            printf("     %s ch%d: %d サンプル ", name[s >> 3], (s & 7) + 1, out.op[s]);
            int shown = 0;
            for (size_t i = start + skip; i < end && shown < 4; i++)
                if (d.op[s][i - 1] != r.op[s][i])
                    printf(" [%d] %d/%d", int(i - start), d.op[s][i - 1], r.op[s][i]), shown++;
            printf("\n");
        }
    }
    return out;
}

void judge(const char* what, int bad, int count, const char* unit)
{
    gItems++;
    gNg += bad != 0;
    printf("%s %s : 違い %d / %d %s\n", bad ? "NG" : "ok", what, bad, count, unit);
    fflush(stdout);
}

void verbose(const char* fmt, ...)
{
    if (!gVerbose)
        return;
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
}

// ---------------------------------------------------------------------------
void addOp(Writes& w, int o, int lo40, int hi40, int tl, int r80, int ra0, int rc0, int re0)
{
    for (const auto& x : Writes{ { 0x40, lo40 }, { 0x40, 0x80 | hi40 }, { 0x60, tl }, { 0x80, r80 }, { 0xa0, ra0 }, { 0xc0, rc0 }, { 0xe0, re0 } })
        w.push_back({ x.first + o, x.second });
}

void wave()
{
    int bad = 0;
    for (int wf = 0; wf < 8; wf++)
    {
        Writes w = { { 0x15, 1 }, { 0x0a, 4 }, { 0x20, 0x87 }, { 0x28, 0x4a }, { 0x30, 1 } };
        for (int o = 0; o < 32; o += 8)
            addOp(w, o, 1 + o / 8, wf << 4, 20, 31, 0, 0, 15);
        w.push_back({ 0x08, 0x78 });
        bad += !compare(w, 800).same();
    }
    judge("波形", bad, 8, "種");
}

void algorithm()
{
    int bad = 0;
    for (int fb = 0; fb < 8; fb++) for (int alg = 0; alg < 8; alg++)
    {
        const int c = (fb + alg) & 7;
        Writes w = { { 0x15, 1 }, { 0x0a, 4 }, { 0x20 + c, 0x80 | fb << 3 | alg }, { 0x28 + c, 0x4a }, { 0x30 + c, 1 } };
        const int mul[4] = { 1, 2, 1, 1 };
        for (int s = 0; s < 4; s++)
            addOp(w, s * 8 + c, mul[s], 0, s == 3 ? 8 : 20, 31, 0, 0, 15);
        w.push_back({ 0x08, 0x78 | c });
        const bool ng = !compare(w, 800).same();
        bad += ng;
        if (ng)
            verbose("   ALG %d FB %d ch%d\n", alg, fb, c + 1);
    }
    judge("アルゴリズムとフィードバック", bad, 64, "通り");
}

// 32 個のオペレータに違う値を入れて、いっしょに鳴らす
void pitch()
{
    const char* const name[3] = { "KC・KF・DT1 と、30h の bit1-0 の移動", "固定周波数と FINE", "MUL・FINE・DT2" };
    for (int kind = 0; kind < 3; kind++)
    {
        int bad = 0, count = 0;
        for (int song = 0; song < (kind == 0 ? 48 : 64); song++)
        {
            Writes w = { { 0x15, 1 }, { 0x0a, 0 } };
            int lo[32], fine[32];
            for (int c = 0; c < 8; c++)
            {
                // 音名の無い KC (下 2 ビットが 3) は選ばない。MUL・FINE は、FINE の項が 20 ビットで
                // 回り込む、いちばん上の音を多めにする
                const int i = song * 8 + c, note = kind == 0 ? i % 96 : c < 4 ? i * 7 % 96 : 92 + c % 4;
                w.push_back({ 0x20 + c, 0x87 });
                w.push_back({ 0x28 + c, note + note / 3 });
                w.push_back({ 0x30 + c, (i * 13 & 63) << 2 | (kind == 0 ? i / 96 : 0) });
                for (int o = c; o < 32; o += 8)
                {
                    const int v = song * 32 + o;
                    lo[o] = kind == 0 ? (o >> 3) * 0x25 : kind == 1 ? v & 127 : v * 5 & 127;
                    fine[o] = kind == 0 ? 0 : kind == 1 ? v >> 7 : v & 15;
                    addOp(w, o, lo[o], fine[o], 0, (kind == 1) << 5 | 31, 0, kind == 2 ? (v >> 4 & 3) << 6 : 0, 15);
                }
            }
            for (int c = 0; c < 8; c++)
                w.push_back({ 0x08, 0x78 | c });
            const Result r = compare(w, 300, 40);
            for (int s = 0; s < 32; s++)
            {
                count++;
                bad += r.op[s] != 0;
                if (r.op[s])
                    verbose("   %s: 40h %02X FINE %d\n", name[kind], lo[s], fine[s]);
            }
        }
        judge(name[kind], bad, count, "通り");
    }
}

// 速さ、KS、D1L、RR、EG シフト、リバーブを乱数で選び、途中で離し、鳴らし直す
void envelope()
{
    for (int ex = 0; ex < 2; ex++)
    {
        std::mt19937 rng(ex + 1);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        int bad = 0;
        const int count = 120;
        for (int k = 0; k < count; k++)
        {
            const int c = below(8), note = below(96), o = below(4) * 8 + c;
            Writes w = { { 0x15, ex }, { 0x0a, 4 }, { 0x20 + c, 0x87 }, { 0x28 + c, note + note / 3 } };
            w.push_back({ 0x40 + o, 1 });
            w.push_back({ 0x60 + o, 0 });
            w.push_back({ 0x80 + o, below(4) << 6 | (below(3) ? 20 + below(12) : below(32)) });
            w.push_back({ 0xa0 + o, below(32) });
            w.push_back({ 0xc0 + o, below(32) });
            if (ex)
                w.push_back({ 0xc0 + o, below(4) << 6 | 0x20 | below(16) });
            w.push_back({ 0xe0 + o, below(256) });
            const Writes setting = w;
            w.push_back({ 0x08, 0x78 | c });
            w.push_back({ wait, 200 + below(2500) });
            w.push_back({ 0x08, c });
            if (below(2))
            {
                w.push_back({ wait, below(300) });
                w.push_back({ 0x08, 0x78 | c });
            }
            if (compare(w, 600).same())
                continue;
            bad++;
            verbose("  ");
            for (const auto& x : setting)
                verbose(" %02X=%02X", x.first, x.second);
            verbose("\n");
        }
        judge(ex ? "エンベロープ (15h = 1。EG シフトとリバーブ)" : "エンベロープ (15h = 0)", bad, count, "通り");
    }
}

// 遅い速さ。32 個のオペレータに違う速さを入れて、長く鳴らす
void slow()
{
    int bad = 0;
    for (int kind = 0; kind < 2; kind++)
    {
        Writes w = { { 0x15, 0 }, { 0x0a, 4 } };
        for (int c = 0; c < 8; c++)
        {
            w.push_back({ 0x20 + c, 0x87 });
            w.push_back({ 0x28 + c, c * 0x10 });        // KS 0 で、速さに 0〜3 が足される
        }
        for (int o = 0; o < 32; o++)
            addOp(w, o, 1, 0, 0, 31, kind == 0 ? o >> 3 : 31, kind == 1 ? o >> 3 : 0, kind == 1 ? 0x10 : 0xf0);
        for (int c = 0; c < 8; c++)
            w.push_back({ 0x08, 0x78 | c });
        const Result r = compare(w, 60000, 40);
        for (int n : r.op)
            bad += n != 0;
    }
    judge("遅い減衰 (D1R と D2R の 0〜3、6 万サンプル)", bad, 64, "通り");
}

// 乱数の音色を 8 音重ね、乱数で鳴らし、離す。曲の間は鍵だけを動かす。ほかの書き込みは、模型では
// 効く時刻が違い、その差が位相と減衰に残る
void song()
{
    for (int ex = 0; ex < 2; ex++)
    {
        int bad = 0;
        const int count = 24;
        for (int k = 0; k < count; k++)
        {
            std::mt19937 rng(k * 2 + ex + 1);
            auto below = [&](uint32_t n) { return int(rng() % n); };
            Writes w = { { 0x15, ex }, { 0x0a, below(2) * 4 } };
            for (int c = 0; c < 8; c++)
            {
                const int note = below(96);
                // EG シフトの掛かった音は、鳴らす前から動いている。強いフィードバックは、その位相の差を
                // いつまでも残すので、15h = 1 の曲では FB を 3 までにする
                w.push_back({ 0x20 + c, below(256) & (ex ? 0xdf : 0xff) });
                w.push_back({ 0x28 + c, note + note / 3 });
                w.push_back({ 0x30 + c, below(256) });
            }
            for (int o = 0; o < 32; o++)
            {
                w.push_back({ 0x40 + o, below(256) });
                w.push_back({ 0x40 + o, below(256) });
                w.push_back({ 0x60 + o, below(50) });
                w.push_back({ 0x80 + o, below(4) << 6 | below(2) * 0x20 | (below(3) ? 20 + below(12) : below(32)) });
                w.push_back({ 0xa0 + o, below(32) });
                w.push_back({ 0xc0 + o, below(4) << 6 | below(32) });
                if (ex)
                    w.push_back({ 0xc0 + o, below(4) << 6 | 0x20 | below(16) });
                w.push_back({ 0xe0 + o, below(256) });
            }
            for (int c = 0; c < 8; c++) w.push_back({ 0x08, 0x78 | c });
            w.push_back({ wait, 100 });
            for (int c = 0; c < 8; c++) w.push_back({ 0x08, c });
            for (int c = 0; c < 8; c++) w.push_back({ 0x08, 0x78 | c });
            for (int i = 0; i < 40; i++)
            {
                const int c = below(8);
                w.push_back({ 0x08, (below(3) ? 0x78 : below(16) << 3) | c });
                w.push_back({ wait, below(below(3) ? 60 : 900) });
                if (!below(3))
                    w.push_back({ 0x08, c });
            }
            const bool ng = !compare(w, 400, 260).same();
            bad += ng;
            if (ng)
                verbose("   15h %d の %d 曲目\n", ex, k + 1);
        }
        judge(ex ? "乱数の曲 (15h = 1)" : "乱数の曲 (15h = 0)", bad, count, "曲");
    }
}

// 2 つの LFO と、1Ch・1Eh の音量を掛けた乱数の曲。LFO のノイズ波形は入れない (opm_cmp の song と
// 同じ理由)
void modulation()
{
    int bad = 0;
    const int count = 32;
    for (int k = 0; k < count; k++)
    {
        std::mt19937 rng(k + 1);
        auto below = [&](uint32_t n) { return int(rng() % n); };
        Writes w;
        int t = 0;
        auto put = [&](int a, int v) { w.push_back({ a, v }); t += (a & ~7) == 0x38 ? 2 * WRITE_SAMPLES : a == wait ? v : WRITE_SAMPLES; };
        // LFO は 8 サンプルの枠で動く。効き始める時刻の差が出ないように、枠の中の決まった所で書く
        auto lfo = [&](int a, int v, int at = 1) { const int pad = (at - t) & 7; if (pad) put(wait, pad); put(a, v); };
        put(0x15, 1); put(0x0a, below(2) * 4);
        lfo(0x09, 2); lfo(0x0f, below(32));
        lfo(0x18, 0xa0 + below(0x50)); lfo(0x16, 0xa0 + below(0x50)); lfo(0x1b, below(3) | below(3) << 2);
        lfo(0x19, 0x80 | below(128)); lfo(0x19, below(128));
        lfo(0x17, 0x80 | below(128)); lfo(0x17, below(128));
        lfo(0x09, 0);
        for (int c = 0; c < 8; c++)
        {
            put(0x20 + c, below(256) & 0xc7); put(0x28 + c, below(128)); put(0x30 + c, below(256)); put(0x38 + c, below(256));
        }
        for (int o = 0; o < 32; o++)
        {
            put(0x40 + o, below(128)); put(0x60 + o, below(50)); put(0x80 + o, below(4) << 6 | (12 + below(20)));
            put(0xa0 + o, below(8) << 5 | below(24)); put(0xc0 + o, below(4) << 6 | below(20)); put(0xe0 + o, below(256));
        }
        // 15h の bit0 が 0 の間は、2 つ目の LFO と音量に届かない
        put(0x15, 0);
        put(0x16, below(256)); put(0x17, below(256)); put(0x1c, below(256)); put(0x1e, below(256));
        for (int c = 0; c < 8; c++) put(0x38 + c, below(256));
        for (int o = 0; o < 32; o++) put(0xa0 + o, below(8) << 5 | below(24));
        put(0x15, 1);
        for (int i = 0; i < 40; i++)
        {
            const int c = below(8);
            put(0x08, i < 8 ? 0x78 | i : !below(3) ? below(16) << 3 | c : 0x78 | c);
            put(wait, below(below(3) ? 60 : 900));
            if (!below(3)) put(below(2) ? 0x1c : 0x1e, below(256));
            if (!below(3)) put(0x08, c);
            // 波形を変え、LFO を頭に戻す
            if (!below(4)) lfo(0x1b, below(3) | below(3) << 2 | below(4) << 4, 4);
        }
        // 書いた瞬間の数サンプルは、効き始める時刻の差なので見ない。LFO や位相の違いなら、続けてずれる
        const Result r = compare(w, 400, 260);
        const bool ng = r.out > 8 || *std::max_element(r.op, r.op + 32) > 4;
        bad += ng;
        if (ng)
            verbose("   %d 曲目\n", k + 1);
    }
    judge("LFO と音量を掛けた乱数の曲", bad, count, "曲");
}

// 合成のレートと、チップの進み方。本来のレートに整数で渡したときは、1 サンプルも飛ばない
void rate()
{
    int bad = 0;
    const int rates[] = { 3579545 / 64, 3579545 / 64 + 1, 44100, 48000, 96000 };
    for (int r : rates)
    {
        FM::OPZ chip;
        chip.Init(3579545, r);
        const int n = r * 4;
        int jump = 0, step = 0;
        unsigned last = chip.volume_count_;
        for (int i = 0; i < n; i++)
        {
            FM::Sample b[2] = {};
            chip.Mix(b, 1);
            const int k = int(chip.volume_count_ - last);
            last = chip.volume_count_;
            step += k;
            jump += k != 1;
        }
        const bool whole = r * 64 / 1000 == 3579545 / 1000;
        const bool ng = whole ? jump != 0 : std::abs(step - 3579545. / 64 * 4) > 2;
        verbose("     レート %d: 4 秒で %d サンプル進む。1 でない所 %d\n", r, step, jump);
        bad += ng;
    }
    judge("合成のレート", bad, int(std::size(rates)), "通り");
}

// 離すのと鳴らすのを、サンプルを進めずに続けて書いたときも、鳴らし直すか。模型には書けない
void retrigger()
{
    int bad = 0;
    for (int s = 0; s < 4; s++)
    {
        FM::OPZ chip;
        chip.Init(4000000, 62500);
        auto run = [&](int n) { int peak = 0; while (n-- > 0) { FM::Sample b[2] = {}; chip.Mix(b, 1); peak = std::max(peak, std::abs(int(b[0]))); } return peak; };
        for (const auto& x : Writes{ { 0x15, 1 }, { 0x0a, 4 }, { 0x20, 7 }, { 0x28, 0x4a }, { 0x30, 1 } }) chip.SetReg(x.first, x.second);
        for (int i = 0; i < 4; i++)
            for (const auto& x : Writes{ { 0x40, 1 }, { 0x60, i == s ? 0 : 127 }, { 0x80, 31 }, { 0xa0, 18 }, { 0xc0, 0 }, { 0xe0, 0xff } }) chip.SetReg(x.first + i * 8, x.second);
        chip.SetReg(0x08, 0x78);
        const int first = run(400);
        run(4000);
        const int faded = run(400);
        chip.SetReg(0x08, 0x00); chip.SetReg(0x08, 0x78);
        const int again = run(400);
        verbose("     %d 番目: 鳴らした直後 %d、減衰 %d、鳴らし直し %d\n", s + 1, first, faded, again);
        bad += !(first > 4000 && faded < first / 4 && again == first);
    }
    judge("同じ時刻の、離しと鳴らし直し", bad, 4, "個");
}

int usage()
{
    fprintf(stderr, "usage: opz_cmp [--only <wave|alg|pitch|env|slow|song|lfo|rate|key>] [-v]\n");
    return 2;
}

} // namespace

int main(int argc, char** argv)
{
    Console console;
    std::string only;
    for (int i = 1; i < argc; i++)
    {
        const std::string a = argv[i];
        if (a == "-v")
            gVerbose = true;
        else if (a == "--only" && i + 1 < argc)
            only = argv[++i];
        else
            return usage();
    }
    const std::pair<const char*, void (*)()> groups[] = {
        { "wave", wave }, { "alg", algorithm }, { "pitch", pitch }, { "env", envelope }, { "slow", slow }, { "song", song },
        { "lfo", modulation }, { "rate", rate }, { "key", retrigger },
    };
    for (const auto& g : groups)
        if (only.empty() || only == g.first)
            g.second();
    if (!gItems)
        return usage();
    printf("%d 項目のうち、違い %d\n", gItems, gNg);
    return gNg ? 1 : 0;
}
