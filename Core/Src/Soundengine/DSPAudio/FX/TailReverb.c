/*
 * TailReverb.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/FX/TailReverb.h"
#include "Soundengine/DSPAudio/MasterFx.h"
#include "Soundengine/config.h"
#include "Soundengine/PerfFx.h"
#include <math.h>
#include <string.h>

#define RVB_FS			(REAL_FS / 2.f)
#define RVB_FRAMES		(OUTPUT_DMA_SIZE / 2)
#define NUM_LINES		8
//modulation of two lines against metallic ringing (samples, Hz)
#define MOD_DEPTH		5.f
#define MOD_LINE_A		0
#define MOD_LINE_B		5
#define MOD_FREQ		0.6f
#define DIFFUSION		0.6f
#define HADAMARD_SCALE	0.35355339f		//1/sqrt(8): the feedback matrix keeps the energy
#define OUTPUT_GAIN		0.35f
//the tail has ended: this long (blocks, > longest line) below about -96 dB
#define SILENT_LEVEL	0.5f
#define SILENT_BLOCKS	200

//prime lengths, 46 - 90 ms. Each is a ring of exactly its delay: a block is read, then
//overwritten by the new one. The modulated lines need room for the longest delay and a block.
#define MOD_ROOM		(RVB_FRAMES + 12)		//12 > 2*MOD_DEPTH + 1
#define LINES(X)		X(0, 1021, MOD_ROOM) X(1, 1153, 0) X(2, 1289, 0) X(3, 1429, 0) \
						X(4, 1583, 0) X(5, 1733, MOD_ROOM) X(6, 1867, 0) X(7, 1999, 0)
#define DIFFUSERS(X)	X(0, 113, 0) X(1, 337, 0) X(2, 149, 0) X(3, 283, 0)

//52 KB, in RAM (cached). float: converting half floats would cost a third of the CPU time
#define BUFFER(i, length, room)		static float line##i[(length) + (room)];
LINES(BUFFER)
#undef BUFFER
#define BUFFER(i, length, room)		static float diff##i[length];
DIFFUSERS(BUFFER)
#undef BUFFER

typedef struct
{
	float* const buf;
	const uint16_t size;
	const uint16_t delay;
	uint16_t pos;
} Ring;
#define RING(i, length, room)		{ line##i, (length) + (room), length, 0 },
static Ring line[NUM_LINES] = { LINES(RING) };
#undef RING
#define RING(i, length, room)		{ diff##i, length, length, 0 },
static Ring diff[4] = { DIFFUSERS(RING) };
#undef RING

static struct
{
	uint8_t running;				//0: silent, nothing to calculate
	uint8_t decayKnob, dampKnob;	//knob positions the coefficients belong to
	uint16_t silent;				//silent blocks
	float send;						//of the effect, at the end of the last block
	float gain[NUM_LINES];
	float damp;
	float lp[NUM_LINES];
	float hp[2];					//input high-pass (its low-pass state)
	float sine, cosine;				//modulation
	float mod[2];
	float inHist[2][6];				//decimator
	float outHist[2][3];			//interpolator
} rvb = { .decayKnob = 0xFF, .dampKnob = 0xFF, .cosine = 1.f, .mod = { MOD_DEPTH, 2.f*MOD_DEPTH } };

//----------------------------------------------------------------------
uint8_t tailReverb_isActive(void)
{
	return masterFx_value[MFX_RVB_SEND] != 0 || rvb.running;
}
//----------------------------------------------------------------------
//frames of a ring from pos on: directly, or copied to tmp if they wrap around
static const float* ringRead(const Ring* r, uint32_t pos, uint32_t frames, float* tmp)
{
	if(pos + frames <= r->size)
		return &r->buf[pos];
	const uint32_t first = r->size - pos;
	memcpy(tmp, &r->buf[pos], first*sizeof(float));
	memcpy(&tmp[first], r->buf, (frames - first)*sizeof(float));
	return tmp;
}
//replace the oldest block of a ring
static void ringWrite(Ring* r, const float* x)
{
	uint32_t pos = r->pos;
	const uint32_t first = pos + RVB_FRAMES <= r->size ? RVB_FRAMES : r->size - pos;
	memcpy(&r->buf[pos], x, first*sizeof(float));
	memcpy(r->buf, &x[first], (RVB_FRAMES - first)*sizeof(float));
	pos += RVB_FRAMES;
	if(pos >= r->size) pos -= r->size;
	r->pos = (uint16_t)pos;
}
static void allpass(Ring* ring, float* x)
{
	float tmp[RVB_FRAMES], w[RVB_FRAMES];
	const float* d = ringRead(ring, ring->pos, RVB_FRAMES, tmp);
	for(uint32_t n=0;n<RVB_FRAMES;n++)
	{
		const float old = d[n];
		const float v = x[n] + DIFFUSION * old;
		w[n] = v;
		x[n] = old - DIFFUSION * v;
	}
	ringWrite(ring, w);
}
//a line read at a fractional delay that moves from length + mod to length + modEnd
static void readMod(const Ring* r, float mod, float modEnd, float* out)
{
	const uint32_t n = (uint32_t)(mod < modEnd ? mod : modEnd);
	int32_t start = (int32_t)r->pos - r->delay - (int32_t)n - 1;
	if(start < 0) start += r->size;
	float tmp[RVB_FRAMES + 1];
	const float* p = ringRead(r, (uint32_t)start, RVB_FRAMES + 1, tmp);
	const float inc = (modEnd - mod) * (1.f / RVB_FRAMES);
	float frac = mod - n;
	float b = p[0];
	for(uint32_t i=0;i<RVB_FRAMES;i++)
	{
		const float a = p[i+1];
		frac += inc;
		out[i] = a + (b - a) * frac;
		b = a;
	}
}
//4 lines at once: damping and decay from in to out, their sum with alternating signs is added to
//the wet signal (lines 0, 2 left and 1, 3 right)
static void damp4(const float* const* in, float (*out)[RVB_FRAMES], const float* gain, float* lp, float damp,
		float* wetL, float* wetR)
{
	const float* const in0 = in[0];
	const float* const in1 = in[1];
	const float* const in2 = in[2];
	const float* const in3 = in[3];
	const float g0 = gain[0], g1 = gain[1], g2 = gain[2], g3 = gain[3];
	float lp0 = lp[0], lp1 = lp[1], lp2 = lp[2], lp3 = lp[3];
	for(uint32_t n=0;n<RVB_FRAMES;n++)
	{
		const float d0 = in0[n], d1 = in1[n], d2 = in2[n], d3 = in3[n];
		lp0 += (d0 - lp0) * damp;
		lp1 += (d1 - lp1) * damp;
		lp2 += (d2 - lp2) * damp;
		lp3 += (d3 - lp3) * damp;
		wetL[n] += d0 - d2;
		wetR[n] += d1 - d3;
		out[0][n] = lp0 * g0;
		out[1][n] = lp1 * g1;
		out[2][n] = lp2 * g2;
		out[3][n] = lp3 * g3;
	}
	lp[0] = lp0;
	lp[1] = lp1;
	lp[2] = lp2;
	lp[3] = lp3;
}
//feedback matrix (fast Hadamard transform) and the new input
static void feedback(float (*d)[RVB_FRAMES], const float* l, const float* r)
{
	for(uint32_t n=0;n<RVB_FRAMES;n++)
	{
		const float a0 = d[0][n]+d[1][n], a1 = d[0][n]-d[1][n], a2 = d[2][n]+d[3][n], a3 = d[2][n]-d[3][n];
		const float a4 = d[4][n]+d[5][n], a5 = d[4][n]-d[5][n], a6 = d[6][n]+d[7][n], a7 = d[6][n]-d[7][n];
		const float b0 = a0+a2, b1 = a1+a3, b2 = a0-a2, b3 = a1-a3;
		const float b4 = a4+a6 + l[n], b5 = a5+a7 + r[n], b6 = a4-a6 + l[n], b7 = a5-a7 + r[n];
		d[0][n] = b0+b4;
		d[1][n] = b1+b5;
		d[2][n] = b2+b6;
		d[3][n] = b3+b7;
		d[4][n] = b0-b4;
		d[5][n] = b1-b5;
		d[6][n] = b2-b6;
		d[7][n] = b3-b7;
	}
}
//half-band low-pass (-1 0 9 16 9 0 -1)/32 in front of the decimation by 2; hist: the last 6
//samples. The output still has the scale of the input
static void decimate(const int32_t* in, float* hist, float* out)
{
	float x0 = hist[0], x1 = hist[1], x2 = hist[2], x3 = hist[3], x4 = hist[4], x5 = hist[5];
	for(uint32_t i=0;i<RVB_FRAMES;i++)
	{
		//x0 ... x7: x1 is the oldest, x7 the newest sample of the filter
		const float x6 = (float)in[0];
		const float x7 = (float)in[2];
		in += 4;
		out[i] = (9.f / 32.f) * (x3 + x5) + 0.5f * x4 - (1.f / 32.f) * (x1 + x7);
		x0 = x2;
		x1 = x3;
		x2 = x4;
		x3 = x5;
		x4 = x6;
		x5 = x7;
	}
	hist[0] = x0;
	hist[1] = x1;
	hist[2] = x2;
	hist[3] = x3;
	hist[4] = x4;
	hist[5] = x5;
}
//the input: the effect's output by its send level, which moves linearly over the block, and the
//sends of the voices. Returns 0 if it is silent
static uint8_t mixInput(const int32_t* fx, const int32_t* sends, uint8_t channels, int32_t* in)
{
	const float sendEnd = masterFx_unit(MFX_RVB_SEND, masterFx_value[MFX_RVB_SEND]) * TAILREVERB_SEND_SCALE;
	float send = rvb.send;
	if(send == 0.f && sendEnd == 0.f)
	{
		if(!sends)
		{
			memset(in, 0, OUTPUT_DMA_SIZE*2*sizeof(int32_t));
			return 0;
		}
		memcpy(in, sends, OUTPUT_DMA_SIZE*2*sizeof(int32_t));
	}
	else
	{
		const float inc = (sendEnd - send) * (1.f / OUTPUT_DMA_SIZE);
		//mono: the left channel on both sides
		const uint32_t right = channels == 2 ? 1 : 0;
		for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=2)
		{
			send += inc;
			in[i]   = (int32_t)((float)fx[i] * send);
			in[i+1] = (int32_t)((float)fx[i+right] * send);
		}
		for(uint32_t i=0;sends && i<OUTPUT_DMA_SIZE*2;i++)
			in[i] += sends[i];
		rvb.send = sendEnd;
	}
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=4)
	{
		if(in[i] | in[i+1] | in[i+2] | in[i+3])
			return 1;
	}
	return 0;
}
//back to the full rate (every second sample from the half-band filter (-1 9 9 -1)/16) and add
//it with the dry signal to out
static void interpolate(const float* wet, float gain, const int32_t* dry, int32_t* out)
{
	const float c0 = gain * (9.f / 16.f);
	const float c1 = gain * (-1.f / 16.f);
	float p0 = wet[0], p1 = wet[1], p2 = wet[2];
	for(uint32_t n=0;n<RVB_FRAMES;n++)
	{
		const float p3 = wet[n+3];
		out[0] += dry[0] + (int32_t)(p1 * gain);
		out[2] += dry[2] + (int32_t)((p1 + p2) * c0 + (p0 + p3) * c1);
		dry += 4;
		out += 4;
		p0 = p1;
		p1 = p2;
		p2 = p3;
	}
}
//----------------------------------------------------------------------
void tailReverb_process(const int32_t* fx, const int32_t* sends, int32_t* out, uint8_t channels)
{
	int32_t in[OUTPUT_DMA_SIZE*2];
	const uint8_t input = mixInput(fx, sends, channels, in);
	//nothing comes in: when the tail has ended too, the reverb sleeps until the next sound
	if(!rvb.running)
	{
		if(!input)
		{
			//the effect's output alone
			for(uint32_t i=0;i<OUTPUT_DMA_SIZE*2;i+=2)
			{
				out[i] += fx[i];
				if(channels == 2) out[i+1] += fx[i+1];
			}
			return;
		}
		rvb.running = 1;
	}

	const uint8_t decayKnob = masterFx_value[MFX_RVB_DECAY];
	const uint8_t dampKnob = masterFx_value[MFX_RVB_DAMP];
	if(decayKnob != rvb.decayKnob)
	{
		rvb.decayKnob = decayKnob;
		//-60 dB after the decay time
		const float perSample = -6.9077553f / (masterFx_unit(MFX_RVB_DECAY, decayKnob) * RVB_FS);
		for(uint32_t i=0;i<NUM_LINES;i++)
			rvb.gain[i] = expf(perSample * line[i].delay) * HADAMARD_SCALE;
	}
	if(dampKnob != rvb.dampKnob)
	{
		rvb.dampKnob = dampKnob;
		rvb.damp = 1.f - expf(-6.2831853f * masterFx_unit(MFX_RVB_DAMP, dampKnob) / RVB_FS);
	}

	float inL[RVB_FRAMES], inR[RVB_FRAMES];
	decimate(in, rvb.inHist[0], inL);
	decimate(in + 1, rvb.inHist[1], inR);

	//the modulation moves linearly over the block
	//sine and cosine: rotated by a small angle per block (its sine is the angle, its cosine
	//1 - angle^2/2), then brought back to length 1
	const float angle = 6.2831853f * MOD_FREQ * RVB_FRAMES / RVB_FS;
	const float cosAngle = 1.f - 0.5f * angle * angle;
	const float sine = rvb.sine * cosAngle + rvb.cosine * angle;
	const float cosine = rvb.cosine * cosAngle - rvb.sine * angle;
	const float norm = 1.5f - 0.5f * (sine * sine + cosine * cosine);
	rvb.sine = sine * norm;
	rvb.cosine = cosine * norm;
	const float modEnd[2] = { MOD_DEPTH * (1.f + rvb.sine), MOD_DEPTH * (1.f + rvb.cosine) };
	//performance effect "dub": as thin as its echoes
	const float dubCutoff = perfFx_dubCutoff();
	const float hpCoef = 6.2831853f / RVB_FS * (dubCutoff > 60.f ? dubCutoff : 60.f);

	//input: without the lowest octave (it would pile up in a long tail), diffused
	const float level = 1.f / (32768.f * TAILREVERB_SEND_SCALE);
	float hpL = rvb.hp[0], hpR = rvb.hp[1];
	for(uint32_t n=0;n<RVB_FRAMES;n++)
	{
		const float l = inL[n] * level;
		const float r = inR[n] * level;
		hpL += (l - hpL) * hpCoef;
		hpR += (r - hpR) * hpCoef;
		inL[n] = l - hpL;
		inR[n] = r - hpR;
	}
	rvb.hp[0] = hpL;
	rvb.hp[1] = hpR;
	allpass(&diff[0], inL);
	allpass(&diff[1], inL);
	allpass(&diff[2], inR);
	allpass(&diff[3], inR);

	//the oldest block of each line. d also holds the copy of a line that wraps around: each value is
	//read before it is replaced
	float d[NUM_LINES][RVB_FRAMES];
	const float* old[NUM_LINES];
	for(uint32_t i=0;i<NUM_LINES;i++)
	{
		old[i] = d[i];
		if(i != MOD_LINE_A && i != MOD_LINE_B)
			old[i] = ringRead(&line[i], line[i].pos, RVB_FRAMES, d[i]);
	}
	readMod(&line[MOD_LINE_A], rvb.mod[0], modEnd[0], d[MOD_LINE_A]);
	readMod(&line[MOD_LINE_B], rvb.mod[1], modEnd[1], d[MOD_LINE_B]);

	float wet[2][3 + RVB_FRAMES] = { { 0.f }, { 0.f } };
	memcpy(wet[0], rvb.outHist[0], sizeof(rvb.outHist[0]));
	memcpy(wet[1], rvb.outHist[1], sizeof(rvb.outHist[1]));
	damp4(&old[0], &d[0], &rvb.gain[0], &rvb.lp[0], rvb.damp, &wet[0][3], &wet[1][3]);
	damp4(&old[4], &d[4], &rvb.gain[4], &rvb.lp[4], rvb.damp, &wet[0][3], &wet[1][3]);

	feedback(d, inL, inR);
	for(uint32_t i=0;i<NUM_LINES;i++)
		ringWrite(&line[i], d[i]);

	rvb.mod[0] = modEnd[0];
	rvb.mod[1] = modEnd[1];

	for(uint32_t ch=0;ch<2;ch++)
	{
		memcpy(rvb.outHist[ch], &wet[ch][RVB_FRAMES], sizeof(rvb.outHist[ch]));
	}
	const float gain = OUTPUT_GAIN * 32768.f;
	//no input: stop after the tail
	float peak = 0.f;
	for(uint32_t n=0;!input && n<RVB_FRAMES;n++)
	{
		const float level = fabsf(wet[0][3+n]) + fabsf(wet[1][3+n]);
		if(level > peak) peak = level;
	}
	if(input || peak * gain > SILENT_LEVEL)
		rvb.silent = 0;
	else if(++rvb.silent >= SILENT_BLOCKS)
	{
		rvb.silent = 0;
		rvb.running = 0;
	}

	if(channels == 2)
	{
		interpolate(wet[0], gain, fx, out);
		interpolate(wet[1], gain, fx + 1, out + 1);
	}
	else
	{
		for(uint32_t n=0;n<3 + RVB_FRAMES;n++)
			wet[0][n] = 0.5f * (wet[0][n] + wet[1][n]);
		interpolate(wet[0], gain, fx, out);
	}
}
