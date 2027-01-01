// ---------------------------------------------------------------------------
//	YM2414 (OPZ)
//	fmgen 0.08 (Copyright (C) cisc 1998, 2003) への追加実装。
//	fmgen 本体と同じ利用条件に従う (リポジトリ直下の readme.txt を参照)。
// ---------------------------------------------------------------------------

#include "headers.h"
#include "misc.h"
#include "opz.h"
#include "opmpitch.h"
#include "fmgeninl.h"

namespace FM
{

// ---------------------------------------------------------------------------
//	表
//
OPZOperator::Table::Table()
{
	const double pi = 3.14159265358979323846;

	// 1/4 周の対数正弦。1024 で 6 dB。.5 ちょうどの所が 1 つあり、チップの表では上に丸まっている
	uint16 quarter[1024];
	for (int i=0; i<1024; i++)
		quarter[i] = uint16(floor(-log(sin((i + 0.5) * pi / 2048)) / log(2.0) * 1024 + 0.501));

	for (int i=0; i<4096; i++)
	{
		for (int w=0; w<8; w++)
		{
			// 波形は、正弦の使い方 (bit2-1) と、対数を 2 倍にするか (bit0) の組み合わせ
			//	0: 1 周、1: 前の半分だけ、2: 前の半分に 1 周ぶん、3: 2 の負の側を正にしたもの
			int form = w >> 1;
			int p = form & 2 ? i * 2 : i;
			bool minus = form == 2 ? (i & 1024) != 0 : (i & 2048) != 0;
			int v = quarter[(p & 1024 ? ~p : p) & 1023] << (w & 1);
			if (form != 0 && (i & 2048))
				v = 0x7fff;
			sine[w][i] = uint16(v | (minus ? 0x8000 : 0));
		}
	}
	for (int i=0; i<1024; i++)
		power[i] = uint16(floor(4096 * pow(2.0, -(i + 1) / 1024.0) + 0.5));
}

const OPZOperator::Table& OPZOperator::GetTable()
{
	static const Table table;
	return table;
}

// ---------------------------------------------------------------------------
//	オペレータ
//
void OPZOperator::Reset()
{
	*this = OPZOperator();
}

void OPZOperator::Set40(uint data)
{
	dt1_ = (data >> 4) & 7;
	mul_ = data & 15;
	changed_ = true;
}

void OPZOperator::Set40Ex(uint data)
{
	wave_ = (data >> 4) & 7;
	fine_ = data & 15;
	changed_ = true;
}

void OPZOperator::Set80(uint data, bool ex)
{
	ks_ = (data >> 6) & 3;
	ar_ = data & 31;
	if (ex)
		fix_ = (data & 0x20) != 0;
	changed_ = true;
}

void OPZOperator::SetA0(uint data, bool ex)
{
	amon_ = (data & 0x80) != 0;
	dr_ = data & 31;
	if (ex)
		volume_ = (data >> 5) & 3;
}

void OPZOperator::SetC0(uint data)
{
	dt2_ = (data >> 6) & 3;
	sr_ = data & 31;
	changed_ = true;
}

void OPZOperator::SetC0Ex(uint data)
{
	egshift_ = (data >> 6) & 3;
	revlevel_ = (data & 8) != 0;
	revrate_ = data & 7;
}

void OPZOperator::SetE0(uint data)
{
	sl_ = (data >> 4) & 15;
	rr_ = data & 15;
}

void OPZOperator::Prepare()
{
	changed_ = false;
	int pitch = OPMPitch::Add(pitch_, pm_, dt2_);
	keycode_ = OPMPitch::KeyCode(pitch);

	// 固定周波数では、DT1 と MUL の場所が RANGE と FREQ になる。キーコードは元の音程から取る
	uint base = fix_ ? (1200 << dt1_) >> 2
		: (OPMPitch::Step(pitch) + Operator::DT1(dt1_, keycode_)) & 0x1ffff;
	// 2 つの項は、別々に 20 ビットで回り込み、別々に切り捨てる
	uint coarse = (mul_ ? base * mul_ : base >> 1) & 0xfffff;
	uint fine = ((base * fine_) & 0xfffff) >> 4;
	step_ = (coarse + fine) & 0xfffff;
}

//	位相を 1 サンプル進め、進める前の値を返す。鳴っていない間も進む。hold の間は 0 に戻し続ける
inline uint OPZOperator::ClockPhase(bool hold)
{
	if (changed_)
		Prepare();
	uint pg = pg_;
	pg_ = ((hold ? 0 : pg_) + step_) & 0xfffff;
	return pg;
}

int OPZOperator::Calc(int mod, uint am, uint volume, bool hold)
{
	const Table& table = GetTable();
	uint level = Min((level_ >> egshift_) + (amon_ ? am : 0), 0xfff);
	uint att = Min(tl_ * 4 + (volume_ ? volume >> (3 - volume_) : 0), 0xfff) + level;
	att = att > 0xfff ? 0xfff : att & ~1;

	uint wave = table.sine[wave_][((ClockPhase(hold) >> 8) + mod) & 0xfff];
	uint log = (wave & 0x7fff) + (att + 1) * 4;
	if (log > 0x3fff)
		log = 0x3fff;
	out_ = (table.power[log & 0x3ff] << 3) >> (log >> 10);
	if (wave & 0x8000)
		out_ = -out_;
	return out_;
}

//	段階の速さに KSR を足したもの (0-63)
uint OPZOperator::GetRate(Phase phase, bool reverb, bool ex) const
{
	uint rate;
	if (reverb && revrate_ && ex && rr_ && phase != attack)
		rate = revrate_ * 2 + 1;
	else switch (phase)
	{
	case attack:	rate = ar_; break;
	case decay:		rate = dr_; break;
	case sustain:	rate = sr_; break;
	default:		rate = (ex && !rr_ ? 11 : rr_) * 2 + 1; break;
	}
	if (!rate)
		return 0;
	return Min(rate * 2 + (keycode_ >> (3 - ks_)), 63);
}

bool OPZOperator::ClockEG(const EGClock& clock, bool key, bool reverb, bool ex)
{
	bool on = key && !key_;
	key_ = key;

	uint rate = GetRate(on ? attack : phase_, reverb, ex);
	bool reached = (level_ >> 6) == (sl_ == 15 ? 31u : sl_) * 2;
	bool quiet = level_ >= 0xf00;

	if (on)
	{
		// 速さ 63 なら一度に最大にし、ほかは −60 dB に置いてからアタックする
		level_ = rate == 63 ? 0 : 2560;
		pg_ = 0;
		phase_ = attack;
		return true;
	}

	Phase now = phase_;
	if (!key)
		phase_ = release;
	else if (now == attack)
		phase_ = level_ ? attack : decay;
	else if (quiet)
		phase_ = release;
	else if (now == decay && reached)
		phase_ = sustain;

	if (now != attack && quiet)
	{
		level_ = bottom;
		return false;
	}

	//	変化量は 2^(n-1)。速さ 40 からは毎サンプル進み、時計の進むサンプルに半分、残りの
	//	2 サンプルに半分を分ける
	int n = 0;
	uint high = rate >> 2;
	if (high < 10)
	{
		uint sum = high + clock.shift;
		n = clock.tick && rate
			&& (sum == 10 || (sum == 11 && (rate & 2)) || (sum == 12 && (rate & 1)));
	}
	else
	{
		static const uint8 more[4] = { 0, 1, 5, 7 };	// bit n が、step n で 1 段増やすか
		int p = Min(high - 9 + ((more[rate & 3] >> clock.step) & 1), 6);
		if (p <= 2)
			n = (p == 1) == clock.tick;
		else
			n = clock.tick ? p - 1 : p - 2;
	}
	if (!n)
		return false;

	if (now == attack)
	{
		// 途中で速さ 63 に変えると、進まなくなる
		if (key && level_ && rate != 63)
			level_ = (level_ + (~int(level_) >> (7 - n))) & 0xfff;
	}
	else if (now != decay || !reached)
	{
		level_ += 1 << (n - 1);
	}
	return false;
}

//	12 dB か 18 dB。EG シフトを掛けた後の大きさで見る
bool OPZOperator::IsReverbLevel() const
{
	return phase_ != attack && (level_ >> egshift_) >= (revlevel_ ? 768u : 512u);
}

// ---------------------------------------------------------------------------
//	チップ
//
OPZ::OPZ()
: ramp_(0), lfo_{ { 127, 15 }, { 127, 15 } }
{
	SetTimerBScale(2);
}

bool OPZ::Init(uint clock, uint rate, bool)
{
	if (!SetRate(clock, rate))
		return false;
	Reset();
	SetVolume(0);
	SetChannelMask(0);
	return true;
}

bool OPZ::SetRate(uint clock, uint rate, bool)
{
	// チップ本来のレートは、整数にならないことがある。1 Hz に満たない差は無いものとする。差を
	// 埋めると、数秒に 1 度、1 サンプルが飛ぶ
	clock_ = rate == clock / 64 || rate == clock / 64 + 1 ? rate * 64 : clock;
	rate_ = rate;
	frac_ = 0;
	// タイマーは、チップの 1 サンプルずつ進める
	SetTimerBase(clock / 64, 1 << 7, 1 << 7);
	return true;
}

void OPZ::Reset()
{
	for (int i=0; i<8; i++)
		ch_[i] = Channel();
	ramp_.Reset();
	regtest_ = reg0a_ = reg15_ = 0;
	eg_timer_ = 0;
	eg_sub_ = 2;
	left_ = right_ = 0;
	out_[0] = out_[1] = 0;
	SetTimerControl(0x30);
	SetTimerA(0, 0);
	SetTimerA(1, 0);
	SetTimerB(0);
	Timer::Reset();
}

void OPZ::SetVolume(int db)
{
	db = Min(db, 20);
	if (db > -192)
		fmvolume = int(16384.0 * pow(10, db / 40.0));
	else
		fmvolume = 0;
}

void OPZ::SetStatus(uint bits)
{
	if (!(status & bits))
	{
		status |= bits;
		Intr(true);
	}
}

void OPZ::ResetStatus(uint bits)
{
	if (status & bits)
	{
		status &= ~bits;
		if (!status)
			Intr(false);
	}
}

//	30h の bit1-0 は、KC を 0・+1・-2・-1 半音動かす。0Ah の bit2 が 1 の間は動かさない。
//	表は [bit1-0][KC の下 2 ビット] で、KC のコードに足す数。音名の無いコードを飛ばすが、
//	そのコードから 1 つ下げるときだけは、動かない
void OPZ::SetPitch(Channel& ch)
{
	static const int8 move[4][4] = { { 0, 0, 0, 0 }, { 1, 1, 2, 2 }, { -3, -3, -2, -2 }, { -2, -1, -1, 0 } };
	int kc = ch.kc + (reg0a_ & 4 ? 0 : move[ch.move][ch.kc & 3]);
	int pitch = OPMPitch::FromKC(Limit(kc, 0x7f, 0), ch.kf);
	for (int i=0; i<4; i++)
		ch.op[i].SetPitch(pitch);
}

// ---------------------------------------------------------------------------
//	レジスタ
//	15h の bit0 が 0 の間、OPM に無いビットは取り込まれない
//
void OPZ::SetReg(uint addr, uint data)
{
	if (addr >= 0x100)
		return;
	bool ex = (reg15_ & 1) != 0;
	Channel& ch = ch_[addr & 7];

	if (addr < 0x08)
	{
		ramp_.SetSpeed(addr, data);
		return;
	}
	if (addr >= 0x40)
	{
		uint slot = addr & 0x1f;
		OPZOperator& op = ch.op[slot >> 3];
		switch (addr >> 5)
		{
		case 2:		ex && (data & 0x80) ? op.Set40Ex(data) : op.Set40(data); break;
		case 3:
			if (ramp_.SetTL(slot, data))
				op.SetLevel(ramp_.GetLevel(slot));
			break;
		case 4:		op.Set80(data, ex); break;
		case 5:		op.SetA0(data, ex); break;
		case 6:		ex && (data & 0x20) ? op.SetC0Ex(data) : op.SetC0(data); break;
		case 7:		op.SetE0(data); break;
		}
		return;
	}
	switch (addr)
	{
	case 0x08:
	{
		// OPM と違い、bit4 が 68h の側 (M2)、bit5 が 70h の側 (C1)
		Channel& c = ch_[data & 7];
		uint8 key = (data >> 3) & 15;
		c.drop |= c.key & ~key;
		c.key = key;
		break;
	}

	case 0x09:
		regtest_ = data;
		break;

	case 0x0a:
		reg0a_ = data;
		for (int i=0; i<8; i++)
			SetPitch(ch_[i]);
		break;

	case 0x0f:
		noise_.SetFreq(data);
		break;

	case 0x10: case 0x11:
		SetTimerA(addr, data);
		break;

	case 0x12:
		SetTimerB(data);
		break;

	case 0x14:
		SetTimerControl(data);
		break;

	case 0x15:
		reg15_ = data;
		break;

	case 0x16:
		if (ex)
			lfo_[1].SetFreq(data);
		break;

	case 0x17:
		if (ex)
			data & 0x80 ? lfo_[1].SetPMD(data) : lfo_[1].SetAMD(data);
		break;

	case 0x18:
		lfo_[0].SetFreq(data);
		break;

	case 0x19:
		data & 0x80 ? lfo_[0].SetPMD(data) : lfo_[0].SetAMD(data);
		break;

	case 0x1b:
		lfo_[0].SetWave(data);
		if (!ex)
			break;
		lfo_[1].SetWave(data >> 2);
		// 書いた瞬間だけ、LFO を頭に戻す
		if (data & 0x10)
			lfo_[0].Restart();
		if (data & 0x20)
			lfo_[1].Restart();
		break;

	case 0x1c: case 0x1e:
		if (ex)
			volume_[addr == 0x1c].Set(data);
		break;
	}
	switch (addr & 0xf8)
	{
	case 0x20:
		ch.pan = (data & 0x80) != 0;
		ch.fb = (data >> 3) & 7;
		ch.alg = data & 7;
		break;

	case 0x28:
		ch.kc = data & 0x7f;
		SetPitch(ch);
		break;

	case 0x30:
		ch.kf = data >> 2;
		if (ex)
			ch.move = data & 3;
		SetPitch(ch);
		break;

	case 0x38:
		ch.pms = (data >> 4) & 7;
		ch.ams = data & 3;
		if (ex)
		{
			ch.pmlfo = (data & 0x80) != 0;
			ch.amlfo = (data & 4) != 0;
			ch.volume = (data & 8) != 0;
		}
		break;
	}
}

// ---------------------------------------------------------------------------
//	合成
//
//	和は 20 ビットで回り込み、18 ビットで頭打ちになり、DAC (YM3012) に送る指数 3 ビット・
//	仮数 10 ビットの形に丸められる。戻り値は 16 ビット
static inline int ToDAC(int s)
{
	s = int(uint(s) << 12) >> 12;
	s = Limit(s, 0x1ffff, -0x20000) >> 2;
	int a = s < 0 ? ~s : s;
	int shift = 0;
	while ((a >> shift) > 0x1ff)
		shift++;
	return s & -(1 << shift);
}

//	出力も、次のサンプルに残すものも無いか
inline bool OPZ::Channel::IsOff() const
{
	return !key && !keym1 && !m1old && op[0].IsOff() && op[1].IsOff() && op[2].IsOff() && op[3].IsOff();
}

inline OPZOperator::EGClock OPZ::GetEGClock(bool tick) const
{
	OPZOperator::EGClock clock = { tick, eg_timer_ & 3, 0 };
	for (uint i=0; i<14 && !clock.shift; i++)
	{
		if (eg_timer_ & (1 << i))
			clock.shift = i + 1;
	}
	return clock;
}

//	LFO と、1Ch・1Eh の音量を 1 サンプル進める
inline void OPZ::ClockLFO()
{
	noise_.Clock();
	volume_count_++;
	for (int i=0; i<2; i++)
	{
		pm_[i][1] = pm_[i][0];
		am_[i][1] = am_[i][0];
		lfo_[i].Clock(noise_, (regtest_ & 2) != 0);
		volume_[i].Clock(volume_count_);
		pm_[i][0] = lfo_[i].GetPM();
		am_[i][0] = lfo_[i].GetAM() >> 3;
	}
}

//	チップの 1 サンプル
//	32 個のオペレータを M1・M2・C1・C2 の順に計算し、結果は 2 つ後のオペレータから使える。
//	M2 への M1 と C1、C2 への C1 は、前のサンプルの値になる。アルゴリズム 1 の M2 への M1 だけは、
//	フィードバックのために取ってある、2 つ前のサンプルの値を使う。
//	左右の和の区切りは OPM と同じ (OPM::MixBlock を参照)
void OPZ::Step()
{
	ramp_.Clock([this](uint slot, uint level) { ch_[slot & 7].op[slot >> 3].SetLevel(level); });
	ClockLFO();

	// EG の時計は、チャンネル 8 の M2 の手前で進む。1 サンプルの区切りも、左右の和と同じく、
	// チャンネル 8 の C2 の手前にある
	bool tick = eg_sub_ == 2;
	OPZOperator::EGClock clock[3];
	clock[0] = GetEGClock(tick);
	if (tick)
		eg_timer_++;
	eg_sub_ = tick ? 0 : eg_sub_ + 1;
	clock[1] = GetEGClock(tick);
	clock[2] = GetEGClock(eg_sub_ == 2);

	bool ex = (reg15_ & 1) != 0;
	bool hold = (regtest_ & 8) != 0;

	int l = left_, r = right_;
	left_ = right_ = 0;
	for (int c=0; c<8; c++)
	{
		Channel& ch = ch_[c];
		if (ch.IsOff())
		{
			for (int i=0; i<4; i++)
				ch.op[i].ClockPhase(hold);
			continue;
		}

		// LFO と音量の値は、32 個を順に計算する途中で替わる。番目は 0 から
		uint am[4], volume[4];
		for (int i=0; i<4; i++)
		{
			int slot = i * 8 + c;
			ch.op[i].SetPM(OPMPitch::PM(pm_[ch.pmlfo][slot < 22], ch.pms));
			am[i] = ch.ams ? am_[ch.amlfo][slot < 15] >> (3 - ch.ams) : 0;
			const OPZVolume& v = volume_[ch.volume];
			if (ch.volume)
				volume[i] = slot < 8 ? v.GetLast() : v.Get();
			else
				volume[i] = slot < 30 ? v.Get() : v.GetNext(volume_count_ + 1);
		}

		int pm1 = ch.op[0].Out(), pc1 = ch.op[2].Out();
		int m1 = ch.op[0].Calc(ch.fb ? ((pm1 + ch.m1old) >> 1) >> (9 - ch.fb) : 0, am[0], volume[0], hold);
		int m2mod = 0, c1mod = 0, c2mod = 0;
		switch (ch.alg)
		{
		case 0:	m2mod = pc1; c1mod = m1; break;
		case 1:	m2mod = ch.m1old + pc1; break;
		case 2:	m2mod = pc1; c2mod = m1; break;
		case 3:	c1mod = m1; c2mod = pc1; break;
		case 4:	c1mod = m1; break;
		case 5:	m2mod = pm1; c1mod = m1; c2mod = m1; break;
		case 6:	c1mod = m1; break;
		}
		int m2 = ch.op[1].Calc(m2mod >> 1, am[1], volume[1], hold);
		if (ch.alg <= 4)
			c2mod += m2;
		int c1 = ch.op[2].Calc(c1mod >> 1, am[2], volume[2], hold);
		int c2 = ch.op[3].Calc(c2mod >> 1, am[3], volume[3], hold);

		ch.m1old = pm1;

		// 4 つとも、C2 の大きさでリバーブに切り替わり、次のサンプルから効く。鳴らし直すと、組になる
		// 2 つが元に戻る。戻るのは、次のサンプルで、鳴らし直したオペレータの番が終わったとき
		bool start = ch.op[3].IsReverbLevel();
		uint on = 0;
		for (int i=0; i<4; i++)
		{
			bool key = i ? (ch.key & (1 << i)) != 0 : ch.keym1;
			if (i ? (ch.drop & (1 << i)) != 0 : ch.dropm1)
				ch.op[i].DropKey();
			on |= ch.op[i].ClockEG(clock[(i + (c == 7)) >> 1], key, ch.reverb[i & 1], ex) << i;
			if (ch.on & (1 << i))
				ch.reverb[i & 1] = false;
		}
		ch.on = on;
		if (start)
			ch.reverb[0] = ch.reverb[1] = true;
		ch.keym1 = ch.key & 1;
		ch.dropm1 = ch.drop & 1;
		ch.drop = 0;

		if (mask_ & (1 << c))
			continue;
		bool both = (reg0a_ & 4) && (ch.move & 1);
		m1 = ch.alg == 7 ? m1 : 0;
		m2 = ch.alg >= 5 ? m2 : 0;
		c1 = ch.alg >= 4 ? c1 : 0;
		if (!ch.pan || both)
		{
			l += m1;
			(c == 7 ? left_ : l) += m2;
			left_ += c1 + c2;
		}
		if (ch.pan || both)
		{
			r += m1 + m2 + c1;
			(c == 7 ? right_ : r) += c2;
		}
	}
	out_[0] = ToDAC(l);
	out_[1] = ToDAC(r);
}

//	合成のレートがチップ本来のレートと違うときは、いちばん新しいサンプルを繰り返すか、飛ばす
void OPZ::Mix(Sample* buffer, int nsamples)
{
	const unsigned long long unit = 64ull * rate_;
	for (; nsamples > 0; nsamples--, buffer += 2)
	{
		for (frac_ += clock_; frac_ >= unit; frac_ -= unit)
		{
			Step();
			EndBlock(1);
		}
		StoreSample(buffer[0], (out_[0] * fmvolume) >> 14);
		StoreSample(buffer[1], (out_[1] * fmvolume) >> 14);
	}
}

}	// namespace FM
