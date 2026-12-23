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
#include <math.h>
#include <string.h>

#define RVB_FS			(REAL_FS / 2.f)
#define RVB_FRAMES		(OUTPUT_DMA_SIZE / 2)
#define NUM_LINES		8
#define LINE_SIZE		2048	//power of 2
#define DIFF_SIZE		512		//power of 2
//modulation of two lines against metallic ringing (samples, Hz)
#define MOD_DEPTH		5.f
#define MOD_FREQ		0.6f
#define DIFFUSION		0.6f
#define HADAMARD_SCALE	0.35355339f		//1/sqrt(8): the feedback matrix keeps the energy
#define OUTPUT_GAIN		0.35f
//the tail has ended: this long (blocks, > longest line) below about -96 dB
#define SILENT_LEVEL	0.5f
#define SILENT_BLOCKS	200

//32 KB + 4 KB, in RAM (cached), samples / 32768
static __fp16 lines[NUM_LINES][LINE_SIZE];
static __fp16 diff[4][DIFF_SIZE];

//prime lengths, 46 - 90 ms; the modulated lines 0 and 5 stay below LINE_SIZE
static const uint16_t lineLength[NUM_LINES] = { 1021, 1153, 1289, 1429, 1583, 1733, 1867, 1999 };
static const uint16_t diffLength[4] = { 113, 337, 149, 283 };

static struct
{
	uint8_t running;
	uint8_t decayKnob, dampKnob;	//knob positions the coefficients belong to
	uint16_t silent;				//silent blocks
	uint32_t pos;
	float send;						//at the end of the last block
	float gain[NUM_LINES];
	float damp;
	float lp[NUM_LINES];
	float hp[2];					//input high-pass (its low-pass state)
	float phase;
	float mod[2];
	float inHist[2][6];				//decimator
	float outHist[2][3];			//interpolator
} rvb = { .decayKnob = 0xFF, .dampKnob = 0xFF, .mod = { MOD_DEPTH, MOD_DEPTH } };

//----------------------------------------------------------------------
uint8_t tailReverb_isActive(void)
{
	if(masterFx_value[MFX_RVB_SEND] != 0)
		rvb.running = 1;
	return rvb.running;
}
//----------------------------------------------------------------------
static inline float allpass(__fp16* buf, uint32_t pos, uint16_t length, float in)
{
	const float d = buf[(pos - length) & (DIFF_SIZE-1)];
	const float v = in + DIFFUSION * d;
	buf[pos & (DIFF_SIZE-1)] = (__fp16)v;
	return d - DIFFUSION * v;
}
//a line read at a fractional delay
static inline float readMod(const __fp16* buf, uint32_t pos, float delay)
{
	const uint32_t n = (uint32_t)delay;
	const float frac = delay - n;
	const float a = buf[(pos - n) & (LINE_SIZE-1)];
	const float b = buf[(pos - n - 1) & (LINE_SIZE-1)];
	return a + (b - a) * frac;
}
//half-band low-pass (-1 0 9 16 9 0 -1)/32 in front of the decimation by 2
static void decimate(const int32_t* in, uint32_t offset, float* hist, float* out)
{
	float x[6 + OUTPUT_DMA_SIZE];
	memcpy(x, hist, 6*sizeof(float));
	for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++)
		x[6+i] = (float)in[2*i + offset] * (1.f / 32768.f);
	for(uint32_t i=0;i<RVB_FRAMES;i++)
	{
		const float* p = &x[2*i + 1];
		out[i] = (9.f * (p[2] + p[4]) + 16.f * p[3] - p[0] - p[6]) * (1.f / 32.f);
	}
	memcpy(hist, &x[OUTPUT_DMA_SIZE], 6*sizeof(float));
}
//----------------------------------------------------------------------
void tailReverb_process(int32_t* bus, uint8_t channels)
{
	const uint8_t decayKnob = masterFx_value[MFX_RVB_DECAY];
	const uint8_t dampKnob = masterFx_value[MFX_RVB_DAMP];
	if(decayKnob != rvb.decayKnob)
	{
		rvb.decayKnob = decayKnob;
		//-60 dB after the decay time
		const float perSample = -6.9077553f / (masterFx_unit(MFX_RVB_DECAY, decayKnob) * RVB_FS);
		for(uint32_t i=0;i<NUM_LINES;i++)
			rvb.gain[i] = expf(perSample * lineLength[i]) * HADAMARD_SCALE;
	}
	if(dampKnob != rvb.dampKnob)
	{
		rvb.dampKnob = dampKnob;
		rvb.damp = 1.f - expf(-6.2831853f * masterFx_unit(MFX_RVB_DAMP, dampKnob) / RVB_FS);
	}

	float inL[RVB_FRAMES], inR[RVB_FRAMES];
	decimate(bus, 0, rvb.inHist[0], inL);
	if(channels == 2)
		decimate(bus, 1, rvb.inHist[1], inR);
	else
		memcpy(inR, inL, sizeof(inR));

	//knob changes and the modulation move linearly over the block
	const float step = 1.f / RVB_FRAMES;
	const float sendEnd = masterFx_unit(MFX_RVB_SEND, masterFx_value[MFX_RVB_SEND]);
	const float sendInc = (sendEnd - rvb.send) * step;
	rvb.phase += 6.2831853f * MOD_FREQ * RVB_FRAMES / RVB_FS;
	if(rvb.phase > 6.2831853f) rvb.phase -= 6.2831853f;
	const float modEnd[2] = { MOD_DEPTH * (1.f + sinf(rvb.phase)), MOD_DEPTH * (1.f + cosf(rvb.phase)) };
	const float modInc[2] = { (modEnd[0] - rvb.mod[0]) * step, (modEnd[1] - rvb.mod[1]) * step };
	const float hpCoef = 6.2831853f * 60.f / RVB_FS;

	float send = rvb.send, mod0 = rvb.mod[0], mod1 = rvb.mod[1];
	float hpL = rvb.hp[0], hpR = rvb.hp[1];
	const float damp = rvb.damp;
	uint32_t pos = rvb.pos;
	float wet[2][3 + RVB_FRAMES];
	memcpy(wet[0], rvb.outHist[0], sizeof(rvb.outHist[0]));
	memcpy(wet[1], rvb.outHist[1], sizeof(rvb.outHist[1]));
	float peak = 0.f;

	for(uint32_t n=0;n<RVB_FRAMES;n++,pos++)
	{
		send += sendInc;
		mod0 += modInc[0];
		mod1 += modInc[1];

		//input: without the lowest octave (it would pile up in a long tail), diffused
		float l = inL[n] * send;
		float r = inR[n] * send;
		hpL += (l - hpL) * hpCoef;
		hpR += (r - hpR) * hpCoef;
		l = allpass(diff[1], pos, diffLength[1], allpass(diff[0], pos, diffLength[0], l - hpL));
		r = allpass(diff[3], pos, diffLength[3], allpass(diff[2], pos, diffLength[2], r - hpR));

		float d[NUM_LINES];
		for(uint32_t i=0;i<NUM_LINES;i++)
			d[i] = lines[i][(pos - lineLength[i]) & (LINE_SIZE-1)];
		d[0] = readMod(lines[0], pos, lineLength[0] + mod0);
		d[5] = readMod(lines[5], pos, lineLength[5] + mod1);

		const float outL = d[0] - d[2] + d[4] - d[6];
		const float outR = d[1] - d[3] + d[5] - d[7];
		wet[0][3+n] = outL;
		wet[1][3+n] = outR;
		const float level = fabsf(outL) + fabsf(outR);
		if(level > peak) peak = level;

		//damping and decay
		for(uint32_t i=0;i<NUM_LINES;i++)
		{
			rvb.lp[i] += (d[i] - rvb.lp[i]) * damp;
			d[i] = rvb.lp[i] * rvb.gain[i];
		}
		//feedback matrix (fast Hadamard transform)
		const float a0 = d[0]+d[1], a1 = d[0]-d[1], a2 = d[2]+d[3], a3 = d[2]-d[3];
		const float a4 = d[4]+d[5], a5 = d[4]-d[5], a6 = d[6]+d[7], a7 = d[6]-d[7];
		const float b0 = a0+a2, b1 = a1+a3, b2 = a0-a2, b3 = a1-a3;
		const float b4 = a4+a6, b5 = a5+a7, b6 = a4-a6, b7 = a5-a7;
		const uint32_t w = pos & (LINE_SIZE-1);
		lines[0][w] = (__fp16)(b0+b4 + l);
		lines[1][w] = (__fp16)(b1+b5 + r);
		lines[2][w] = (__fp16)(b2+b6 + l);
		lines[3][w] = (__fp16)(b3+b7 + r);
		lines[4][w] = (__fp16)(b0-b4 - l);
		lines[5][w] = (__fp16)(b1-b5 - r);
		lines[6][w] = (__fp16)(b2-b6 - l);
		lines[7][w] = (__fp16)(b3-b7 - r);
	}

	rvb.pos = pos;
	rvb.send = sendEnd;
	rvb.mod[0] = modEnd[0];
	rvb.mod[1] = modEnd[1];
	rvb.hp[0] = hpL;
	rvb.hp[1] = hpR;

	//back to the full rate: every second sample from the half-band filter (-1 9 9 -1)/16
	const float gain = OUTPUT_GAIN * 32768.f;
	for(uint32_t ch=0;ch<2;ch++)
	{
		const float* p = wet[ch];
		float out[OUTPUT_DMA_SIZE];
		for(uint32_t n=0;n<RVB_FRAMES;n++,p++)
		{
			out[2*n]   = p[1] * gain;
			out[2*n+1] = (9.f * (p[1] + p[2]) - p[0] - p[3]) * (gain / 16.f);
		}
		if(channels == 2)
		{
			for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++) bus[2*i + ch] += (int32_t)out[i];
		}
		else
		{
			for(uint32_t i=0;i<OUTPUT_DMA_SIZE;i++) bus[2*i] += (int32_t)(out[i] * 0.5f);
		}
		memcpy(rvb.outHist[ch], &wet[ch][RVB_FRAMES], sizeof(rvb.outHist[ch]));
	}

	//send down: stop after the tail
	if(sendEnd > 0.f || peak * gain > SILENT_LEVEL)
		rvb.silent = 0;
	else if(++rvb.silent >= SILENT_BLOCKS)
	{
		rvb.silent = 0;
		rvb.running = 0;
	}
}
