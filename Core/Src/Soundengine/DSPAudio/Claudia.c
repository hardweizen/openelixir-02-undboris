/*
 * Claudia.c
 *
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of OpenElixir-02, based on the LXR firmware. It is
 * licensed under the GNU General Public License version 3, with the
 * additional permission and terms in NOTICE.md. See LICENSE and NOTICE.md in
 * the root of the repository.
 */
#include "Soundengine/DSPAudio/Claudia.h"
#include "Soundengine/DSPAudio/VoiceSlot.h"
#include "Soundengine/config.h"
#include <math.h>
#include <string.h>

#define HALF_BLOCK		(CLAUDIA_BLOCK_SIZE / 2)
#define POS_SHIFT		18							//positions: 14 bits sample, 18 bits fraction, wrap around by themselves
#define SILENCE			0xff						//mu-law 0
#define MIN_EDGE		22.f						//1 ms, softest possible hard edge
#define SEAM			32							//samples over which new and old recording are joined
#define GUARD			(HALF_BLOCK + 2.f)			//distance to the recording position
#define FEEDBACK_HP		0.0114f						//high-pass in the feedback, 40 Hz: no rumble or offset builds up
#define MAX_JITTER		6000.f						//random distances: random positions up to here
_Static_assert(CLAUDIA_LEN == 1 << (32 - POS_SHIFT), "positions wrap around with the recording");

typedef struct
{
	uint32_t pos, inc;
	float t, len;			//samples since the start, length
	float slope;			//1 / edge
	uint8_t start;			//first sample in the next block
	uint8_t active;
} Grain;

static const int16_t claudia_mulaw[256] =
{
	-32124, -31100, -30076, -29052, -28028, -27004, -25980, -24956, -23932, -22908, -21884, -20860, -19836, -18812, -17788, -16764,
	-15996, -15484, -14972, -14460, -13948, -13436, -12924, -12412, -11900, -11388, -10876, -10364, -9852, -9340, -8828, -8316,
	-7932, -7676, -7420, -7164, -6908, -6652, -6396, -6140, -5884, -5628, -5372, -5116, -4860, -4604, -4348, -4092,
	-3900, -3772, -3644, -3516, -3388, -3260, -3132, -3004, -2876, -2748, -2620, -2492, -2364, -2236, -2108, -1980,
	-1884, -1820, -1756, -1692, -1628, -1564, -1500, -1436, -1372, -1308, -1244, -1180, -1116, -1052, -988, -924,
	-876, -844, -812, -780, -748, -716, -684, -652, -620, -588, -556, -524, -492, -460, -428, -396,
	-372, -356, -340, -324, -308, -292, -276, -260, -244, -228, -212, -196, -180, -164, -148, -132,
	-120, -112, -104, -96, -88, -80, -72, -64, -56, -48, -40, -32, -24, -16, -8, 0,
	32124, 31100, 30076, 29052, 28028, 27004, 25980, 24956, 23932, 22908, 21884, 20860, 19836, 18812, 17788, 16764,
	15996, 15484, 14972, 14460, 13948, 13436, 12924, 12412, 11900, 11388, 10876, 10364, 9852, 9340, 8828, 8316,
	7932, 7676, 7420, 7164, 6908, 6652, 6396, 6140, 5884, 5628, 5372, 5116, 4860, 4604, 4348, 4092,
	3900, 3772, 3644, 3516, 3388, 3260, 3132, 3004, 2876, 2748, 2620, 2492, 2364, 2236, 2108, 1980,
	1884, 1820, 1756, 1692, 1628, 1564, 1500, 1436, 1372, 1308, 1244, 1180, 1116, 1052, 988, 924,
	876, 844, 812, 780, 748, 716, 684, 652, 620, 588, 556, 524, 492, 460, 428, 396,
	372, 356, 340, 324, 308, 292, 276, 260, 244, 228, 212, 196, 180, 164, 148, 132,
	120, 112, 104, 96, 88, 80, 72, 64, 56, 48, 40, 32, 24, 16, 8, 0,
};

static uint8_t claudia_tape[CLAUDIA_LEN];
INDTCMZ static struct
{
	Grain grain[CLAUDIA_GRAINS];
	uint32_t head;				//next sample to record
	uint32_t silent;			//samples of silence recorded since the last sound
	uint32_t noise;
	float wait;					//samples until the next grain
	float norm;					//level compensation of the last block
	float dry;					//level of the input track in the last block
	float wet;					//level of the grains in the last block
	float in[6], out[4];		//history of the half band filters
	float fb[HALF_BLOCK];		//the last block of grains
	float fbLow;				//state of its high-pass
	uint8_t fbValid;			//there was one
	uint8_t frozen;
	uint8_t seam;				//samples of the joint still to come
	int16_t seamFrom;
} c;

//------------------------------------------------------------------------------------
static float claudia_random(void)	//[0:1)
{
	c.noise = c.noise * 1664525u + 1013904223u;
	return (float)(c.noise >> 8) * (1.f / 16777216.f);
}
//------------------------------------------------------------------------------------
static uint8_t claudia_encode(int32_t x)
{
	const uint8_t sign = x < 0 ? 0x80 : 0;
	if(sign) x = -x;
	if(x > 32635) x = 32635;
	x += 0x84;
	const uint8_t e = (uint8_t)(24 - __CLZ((uint32_t)x));	//position of the first bit - 7
	return (uint8_t)~(sign | (e << 4) | ((x >> (e + 3)) & 0x0f));
}
//------------------------------------------------------------------------------------
static float claudia_clamp(const float x, const float max)
{
	return x < 0.f ? 0.f : x > max ? max : x;
}
//------------------------------------------------------------------------------------
uint8_t claudia_slot(void)
{
	uint8_t slot = 0;
	while(slot < NUM_VOICE_SLOTS && voiceSlots[slot].engine != ENGINE_CLAUDIA)
		slot++;
	return slot;
}
//------------------------------------------------------------------------------------
void claudia_init(ClaudiaSettings* s, const uint8_t slot)
{
	memset(s, 0, sizeof(*s));
	s->mix = 64.f;
	s->input = slot ? slot - 1 : 0;		//the left neighbour
	for(uint8_t i=0;i<NUM_VOICE_SLOTS;i++)
	{
		if(i != slot && voiceSlots[i].engine == ENGINE_CLAUDIA)
			return;
	}
	memset(&c, 0, sizeof(c));
	memset(claudia_tape, SILENCE, sizeof(claudia_tape));
	c.silent = CLAUDIA_LEN;
	c.dry = 1.f;
	c.wet = 1.f;
	c.noise = 1;
}
//------------------------------------------------------------------------------------
float claudia_grainMs(const float size)
{
	return 10.f * powf(35.f, size * (1.f / 127.f));		//10 - 350 ms
}
//------------------------------------------------------------------------------------
float claudia_overlap(const float density)
{
	return 0.5f * exp2f(fabsf(density - 64.f) * (4.f / 63.f));	//0.5 - 8 grains at a time
}
//------------------------------------------------------------------------------------
//rounds off peaks: 1 up to 1.5
static float claudia_softClip(float x)
{
	x = x > 1.5f ? 1.5f : x < -1.5f ? -1.5f : x;
	return x - x*x*x * (4.f/27.f);
}
//------------------------------------------------------------------------------------
//one block at the full rate
static void claudia_record(const int16_t* data)
{
	const ClaudiaSettings* s = &voiceSlots[claudia_slot()].u.shard.e.claudia;
	const uint8_t freeze = s->freeze > 0.f;
	if(freeze != c.frozen)
	{
		c.frozen = freeze;
		const int16_t last = claudia_mulaw[claudia_tape[(c.head - 1) & (CLAUDIA_LEN - 1)]];
		if(freeze)
		{
			//the newest sample is followed by the oldest one now: join them
			for(uint32_t i=0;i<SEAM;i++)
			{
				uint8_t* const x = &claudia_tape[(c.head + i) & (CLAUDIA_LEN - 1)];
				*x = claudia_encode((last * (int32_t)(SEAM - 1 - i) + claudia_mulaw[*x] * (int32_t)(i + 1)) / SEAM);
			}
		}
		else
		{
			c.seam = SEAM;
			c.seamFrom = last;
		}
	}
	const uint8_t fbValid = c.fbValid;
	c.fbValid = 0;
	if(freeze)
		return;
	//the feedback has the place of the pulse width
	const float amount = claudia_clamp(voiceSlots[claudia_slot()].u.shard.pwm, 1.f);

	//half band filter, every other sample
	float x[CLAUDIA_BLOCK_SIZE + 6];
	memcpy(x, c.in, sizeof(c.in));
	for(uint32_t i=0;i<CLAUDIA_BLOCK_SIZE;i++)
		x[i+6] = data[i];
	memcpy(c.in, &x[CLAUDIA_BLOCK_SIZE], sizeof(c.in));
	for(uint32_t i=0;i<HALF_BLOCK;i++)
	{
		const float* p = &x[2*i + 1];
		float in = 0.5f * p[2] + (9.f/32.f) * (p[1] + p[3]) - (1.f/32.f) * (p[-1] + p[5]);
		if(fbValid)
		{
			c.fbLow += FEEDBACK_HP * (c.fb[i] - c.fbLow);
			if(amount > 0.f)
				in = 32767.f * claudia_softClip(in * (1.f/32768.f) + amount * (c.fb[i] - c.fbLow));
		}
		int32_t y = (int32_t)in;
		c.silent = y > 1 || y < -1 ? 0 : c.silent < CLAUDIA_LEN ? c.silent + 1 : c.silent;
		if(c.seam)
		{
			c.seam--;
			y = (y * (SEAM - 1 - c.seam) + c.seamFrom * (c.seam + 1)) / SEAM;
		}
		claudia_tape[c.head] = claudia_encode(y);
		c.head = (c.head + 1) & (CLAUDIA_LEN - 1);
	}
}
//------------------------------------------------------------------------------------
uint8_t claudia_begin(void)
{
	const uint8_t slot = claudia_slot();
	if(slot >= NUM_VOICE_SLOTS || slot == 0)
		return CLAUDIA_NO_INPUT;
	return (uint8_t)(claudia_clamp(voiceSlots[slot].u.shard.e.claudia.input, slot - 1) + 0.5f);
}
//------------------------------------------------------------------------------------
void claudia_tap(int16_t* data)
{
	claudia_record(data);
	//dry/wet: full level up to the middle, silent at the top
	const float x = claudia_clamp((127.f - voiceSlots[claudia_slot()].u.shard.e.claudia.mix) * (1.f / 63.f), 1.f);
	const float dry = x * x;
	if(dry == 1.f && c.dry == 1.f)
		return;
	const float step = (dry - c.dry) * (1.f / CLAUDIA_BLOCK_SIZE);
	for(uint32_t i=0;i<CLAUDIA_BLOCK_SIZE;i++)
	{
		c.dry += step;
		data[i] = (int16_t)(data[i] * c.dry);
	}
	c.dry = dry;
}
//------------------------------------------------------------------------------------
static void claudia_startGrain(const float len, const float edge, const float ratio, const float position, const float jitter, const uint8_t start)
{
	Grain* g = NULL;
	for(uint8_t i=0;i<CLAUDIA_GRAINS && !g;i++)
	{
		if(!c.grain[i].active)
			g = &c.grain[i];
	}
	if(!g)
		return;

	//distance to the recording position: the grain must meet neither it nor the oldest sample while
	//it plays
	float nearest, farthest = CLAUDIA_LEN - GUARD - SEAM;
	if(c.frozen)
		nearest = len * ratio + 2.f;
	else
	{
		nearest = GUARD * (1.f + ratio);
		if(ratio > 1.f) nearest += len * (ratio - 1.f);
		else farthest -= len * (1.f - ratio);
	}
	float range = farthest - nearest;
	if(range < 0.f) range = 0.f;
	float back = position * range;
	if(jitter > 0.f)
		back += (2.f * claudia_random() - 1.f) * jitter;
	back = nearest + claudia_clamp(back, range);

	const float samples = floorf(back);
	//(+ start: grains of the same position keep the same delay, wherever in the block they start)
	g->pos = ((c.head + (c.frozen ? 0 : start) - (uint32_t)samples) << POS_SHIFT) - (uint32_t)((back - samples) * (1 << POS_SHIFT));
	g->inc = (uint32_t)(ratio * (1 << POS_SHIFT));
	g->t = 0.f;
	g->len = len;
	g->slope = 1.f / edge;
	g->start = start;
	g->active = 1;
}
//------------------------------------------------------------------------------------
static void claudia_addGrain(Grain* g, float* mix)
{
	uint32_t pos = g->pos;
	float t = g->t;
	uint32_t i = g->start;
	g->start = 0;
	for(;i<HALF_BLOCK;i++)
	{
		const float left = g->len - t;
		if(left <= 0.f)
		{
			g->active = 0;
			break;
		}
		float env = (t < left ? t : left) * g->slope;
		if(env > 1.f) env = 1.f;
		env = env * env * (3.f - 2.f * env);
		const uint32_t n = pos >> POS_SHIFT;
		const float a = claudia_mulaw[claudia_tape[n]];
		const float b = claudia_mulaw[claudia_tape[(n + 1) & (CLAUDIA_LEN - 1)]];
		mix[i] += env * (a + (b - a) * (float)(pos & ((1 << POS_SHIFT) - 1)) * (1.f / (1 << POS_SHIFT)));
		pos += g->inc;
		t += 1.f;
	}
	g->pos = pos;
	g->t = t;
}
//------------------------------------------------------------------------------------
void claudia_render(const ClaudiaSettings* s, const uint8_t strike, const float speed, float* out)
{
	//4 octaves: up to two higher, two lower
	float ratio = speed < 0.25f ? 0.25f : speed > 4.f ? 4.f : speed;
	if(fabsf(ratio - 1.f) < 0.002f) ratio = 1.f;		//fine in the middle is a little flat
	//a grain has to fit into the recording: high, long ones get shorter, the pitch stays right
	float len = claudia_grainMs(claudia_clamp(s->size, 127.f)) * (CLAUDIA_RATE / 1000.f);
	const float maxLen = (CLAUDIA_LEN * 0.9f) / ratio;
	if(len > maxLen) len = maxLen;
	const float density = claudia_clamp(s->density, 127.f);
	const uint8_t random = density > 64.5f;
	const float overlap = claudia_overlap(density);
	float edge = claudia_clamp(s->texture, 127.f) * (0.5f / 127.f) * len;
	if(edge < MIN_EDGE) edge = MIN_EDGE;
	const float jitter = random ? (density - 64.f) * (MAX_JITTER / 63.f) : 0.f;
	const float interval = len / overlap;

	//an empty recording sounds like nothing. Its last sound has left the reach of all grains
	const uint8_t empty = c.silent >= CLAUDIA_LEN;
	float mix[HALF_BLOCK + 4];
	memcpy(mix, c.out, sizeof(c.out));
	memset(&mix[4], 0, HALF_BLOCK * sizeof(float));

	if(strike)
		c.wait = 0.f;
	if(c.wait > 2.f * interval)
		c.wait = 2.f * interval;
	while(c.wait < HALF_BLOCK)
	{
		if(!empty)
			claudia_startGrain(len, edge, ratio, claudia_clamp(s->position, 127.f) * (1.f / 127.f), jitter, (uint8_t)c.wait);
		c.wait += random ? interval * (0.2f + 1.6f * claudia_random()) : interval;
	}
	c.wait -= HALF_BLOCK;
	for(uint8_t i=0;i<CLAUDIA_GRAINS;i++)
	{
		if(c.grain[i].active)
			claudia_addGrain(&c.grain[i], &mix[4]);
	}
	memcpy(c.out, &mix[HALF_BLOCK], sizeof(c.out));

	//Level: grains from the same place at the original pitch add up like one signal, others like noise
	const float sum = overlap * (1.f - edge / len);
	const float alike = random || c.frozen ? 0.f : 1.f / (1.f + fabsf(ratio - 1.f) * len * 0.125f);
	const float target = sum > 1.f ? powf(sum, -0.5f - 0.5f * alike) : 1.f;
	if(c.norm == 0.f) c.norm = target;
	const float next = c.norm + 0.1f * (target - c.norm);
	const float step = (next - c.norm) * (1.f / HALF_BLOCK);

	//dry/wet: silent at the bottom, full level from the middle up. The feedback doesn't depend on it
	const float x = claudia_clamp(s->mix * (1.f / 64.f), 1.f);
	const float wetStep = (x * x - c.wet) * (1.f / HALF_BLOCK);

	//back to the full rate, peaks are rounded off
	for(uint32_t i=0;i<HALF_BLOCK;i++)
	{
		const float gain = c.norm * (1.f / 32768.f);
		c.norm += step;
		const float y[2] = { mix[i+1], (9.f/16.f) * (mix[i+1] + mix[i+2]) - (1.f/16.f) * (mix[i] + mix[i+3]) };
		for(uint8_t k=0;k<2;k++)
		{
			const float grains = claudia_softClip(y[k] * gain);
			if(k == 0)
				c.fb[i] = grains;
			out[2*i + k] = grains * c.wet;
		}
		c.wet += wetStep;
	}
	c.wet = x * x;
	c.norm = next;
	c.fbValid = 1;
}
