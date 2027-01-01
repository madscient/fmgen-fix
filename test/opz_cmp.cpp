// fmgen の OPZ を、YM2414-LLE (ダイショットから起こした模型) と 1 サンプルずつ比べる。
//
//   opz_cmp [--only <組>] [-v]
//
// 両方に同じ書き込みをし、32 個のオペレータの 16 ビットの出力と、左右の DAC の出力を全部比べる。
// 組は wave、alg、pitch、env、slow、song。-v は、食い違った設定と、その頭の値も出す。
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
    Fmgen() { m_chip.Init(4000000, 62500); }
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
    for (const auto& x : w)
    {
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
    for (size_t i = start + skip; i < end; i++)
    {
        for (int s = 0; s < 32; s++)
            out.op[s] += d.op[s][i - 1] != r.op[s][i];
        if (i >= start + skip + 3)
            out.out += d.left[i - 3] != r.left[i] || d.right[i - 3] != r.right[i];
    }
    if (gVerbose && !out.same())
    {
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

int usage()
{
    fprintf(stderr, "usage: opz_cmp [--only <wave|alg|pitch|env|slow|song>] [-v]\n");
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
    };
    for (const auto& g : groups)
        if (only.empty() || only == g.first)
            g.second();
    if (!gItems)
        return usage();
    printf("%d 項目のうち、違い %d\n", gItems, gNg);
    return gNg ? 1 : 0;
}
