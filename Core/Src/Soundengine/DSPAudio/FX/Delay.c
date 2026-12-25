/*
 * Delay.c
 *
 *  Created on: 30.08.2020
 *      Author: julian
 *
 * Copyright (C) 2012-2026 Erica Synths
 * SPDX-License-Identifier: GPL-3.0-only
 *
 * This file is part of the LXR firmware. It is licensed under the GNU General
 * Public License version 3, with the additional permission and terms in
 * NOTICE.md. See LICENSE and NOTICE.md in the root of the repository.
 */


#include "Soundengine/DSPAudio/FX/Delay.h"
#include "Soundengine/DSPAudio/mixer.h"

void Delay_init(Delay* d)
{


	d->pendingDelayTime = 0.f;
	d->syncedSamples = 0;
	d->timePending = 0;
	d->oldRead = d->newRead = 0;
	d->fracReadNew = d->fracReadOld = 0;
	d->write = FX_BUFFER_SIZE/20-10;

	d->feedback = 0.7f;
	//lp.setFreq(1);
	//d->rateFilter.setFreq(CALC_FILTER_FREQ(5000));

	//lpShaper.setShape(0.9f);
	//hpShaper.setShape(-0.9f);
	d->interpStep = d->interpValue = 0;

	initOnePole(&d->tone);
	initOnePole(&d->tone2);
}

float interpolate_s16(float a, float b, float x)
{
	return a*(1-x) + b*x;
}

void Delay_calcBufferPingPong(Delay* d, uint8_t bufferIdx)
{
	const uint32_t halfsize = FX_BUFFER_SIZE>>1;

	if(bufferIdx==0)
	{
		//calc with read pointer 0
		uint32_t pos2 = d->oldRead+1;
		pos2 = pos2 & (halfsize);
		d->tmpBuffer[0] = interpolate_s16((float)FX_BUFFER[d->oldRead], (float)FX_BUFFER[pos2],d->fracReadOld)*32767.f ;
		d->tmpBuffer2[0] = interpolate_s16((float)FX_BUFFER[halfsize + d->oldRead], (float)FX_BUFFER[halfsize + pos2],d->fracReadOld)*32767.f ;
		d->oldRead++;
		d->oldRead = d->oldRead & (halfsize);
	} else
	{
		//calc with read pointetr 2
		uint32_t pos2 = d->newRead+1;
		pos2 = pos2 & (halfsize);
		d->tmpBuffer[1] = interpolate_s16((float)FX_BUFFER[d->newRead], (float)FX_BUFFER[pos2],d->fracReadNew)*32767.f;
		d->tmpBuffer2[1] = interpolate_s16((float)FX_BUFFER[halfsize + d->newRead], (float)FX_BUFFER[halfsize + pos2],d->fracReadNew)*32767.f;
		d->newRead++;
		d->newRead = d->newRead & (halfsize);
	}

}

void Delay_calcBuffer(Delay* d, uint8_t bufferIdx)
{
	if(bufferIdx==0)
	{
		//calc with read pointer 0
		uint32_t pos2 = d->oldRead+1;
		pos2 = pos2 & (FX_BUFFER_SIZE);
		d->tmpBuffer[0] = interpolate_s16((float)FX_BUFFER[d->oldRead], (float)FX_BUFFER[pos2],d->fracReadOld)*32767.f ;
		d->oldRead++;
		d->oldRead = d->oldRead & (FX_BUFFER_SIZE);
	} else
	{
		//calc with read pointetr 2
		uint32_t pos2 = d->newRead+1;
		pos2 = pos2 & (FX_BUFFER_SIZE);
		d->tmpBuffer[1] = interpolate_s16((float)FX_BUFFER[d->newRead], (float)FX_BUFFER[pos2],d->fracReadNew)*32767.f ;;
		d->newRead++;
		d->newRead = d->newRead & (FX_BUFFER_SIZE);
	}
}


//-----------------------------------------------------------------------
//The delay time stands still (no crossfade) nearly always. These loops do exactly the same as the
//general ones below for that case, but keep the state in registers: a good third less CPU time
static inline int16_t Delay_read(const __fp16* buf, uint32_t pos, uint32_t mask, float frac)
{
	return interpolate_s16((float)buf[pos], (float)buf[(pos+1) & mask], frac)*32767.f;
}
static inline __fp16 Delay_feedback(int16_t in, int16_t wet, float feedback)
{
	//a 16 bit value / 32767: only -32768 is out of range
	const int16_t itg = (__QADD16(in, (int16_t)(wet*feedback)));
	float val = itg/32767.f;
	if(val < -1.f) val = -1.f;
	return (__fp16)val;
}
static inline int16_t Delay_mix(int16_t dry, int16_t wet, float dryWet)
{
	return __SSAT(dry + __SSAT((wet - dry) * dryWet,16),16);
}
static void Delay_processSteady(Delay *d, const int16_t *fxBuffer, int32_t* out, uint32_t size, uint8_t channels, float dryWet)
{
	const float toneR = d->tone.r;
	float toneB = d->tone.b;
	const float frac = d->fracReadOld;
	const float feedback = d->feedback;
	uint32_t read = d->oldRead;
	uint32_t write = d->write;
	for(uint32_t i=0;i<size;i++)
	{
		int16_t wet = Delay_read(FX_BUFFER, read, FX_BUFFER_SIZE, frac);
		read = (read+1) & FX_BUFFER_SIZE;
		//calcOnePole() in float: the same result
		toneB = fmaf(toneR, (float)wet - toneB, toneB);
		wet = toneB;

		const int16_t inL = fxBuffer[0];
		const int16_t inR = fxBuffer[1];
		fxBuffer += 2;
		//both stereo channels together for a mono delay
		FX_BUFFER[write] = Delay_feedback((int16_t)__QADD16(inL, inR), wet, feedback);
		write = (write+1) & FX_BUFFER_SIZE;

		out[0] += Delay_mix(inL, wet, dryWet);
		if(channels == 2) out[1] += Delay_mix(inR, wet, dryWet);
		out += 2;
	}
	d->tone.b = toneB;
	d->oldRead = read;
	d->write = write;
}
static void Delay_processPingPongSteady(Delay *d, const int16_t *fxBuffer, int32_t* out, uint32_t size, uint8_t channels, float dryWet)
{
	const uint32_t mask = FX_BUFFER_SIZE>>1;
	__fp16* const bufL = FX_BUFFER;
	__fp16* const bufR = &FX_BUFFER[mask];
	const float toneR = d->tone.r;
	float toneB = d->tone.b;
	const float tone2R = d->tone2.r;
	float tone2B = d->tone2.b;
	const float frac = d->fracReadOld;
	const float feedback = d->feedback;
	uint32_t read = d->oldRead;
	uint32_t write = d->write;
	for(uint32_t i=0;i<size;i++)
	{
		int16_t wetL = Delay_read(bufL, read, mask, frac);
		int16_t wetR = Delay_read(bufR, read, mask, frac);
		read = (read+1) & mask;
		//calcOnePole() in float: the same result
		toneB = fmaf(toneR, (float)wetL - toneB, toneB);
		tone2B = fmaf(tone2R, (float)wetR - tone2B, tone2B);
		wetL = toneB;
		wetR = tone2B;

		const int16_t inL = fxBuffer[0];
		const int16_t inR = fxBuffer[1];
		fxBuffer += 2;
		bufR[write] = Delay_feedback(inL, wetL, feedback);
		bufL[write] = Delay_feedback(inR, wetR, feedback);
		write = (write+1) & mask;

		out[0] += Delay_mix(inL, wetL, dryWet);
		if(channels == 2) out[1] += Delay_mix(inR, wetR, dryWet);
		out += 2;
	}
	d->tone.b = toneB;
	d->tone2.b = tone2B;
	d->oldRead = read;
	d->write = write;
}
//-----------------------------------------------------------------------
void Delay_processPingPong(Delay *d, int16_t *fxBuffer,int32_t* outL, int32_t* outR, uint16_t size,  uint8_t channels, float dryWet)
{
	//each ping-pong line uses half of the buffer. After switching from the normal
	//delay the pointers can still be in the upper half, and the right line
	//would read and write up to 32 KB past FX_BUFFER: keep them inside.
	d->oldRead	&= FX_BUFFER_SIZE>>1;
	d->newRead	&= FX_BUFFER_SIZE>>1;
	d->write	&= FX_BUFFER_SIZE>>1;

	if(d->interpValue <= 0.f && !d->timePending)
	{
		Delay_processPingPongSteady(d, fxBuffer, outL, size, channels, dryWet);
		return;
	}

	int32_t x;
	int32_t* stereoOut = outL;

	for(uint8_t i=0;i<size;i++)
	{

		const uint8_t idx1 = i*2;
		const uint8_t idx2 = i*2+1;


			int16_t outL, outR;


			if(d->interpValue <= 0.f) //no parameter change in progress -> no crossfade
			{
				Delay_calcBufferPingPong(d, 0);
				outL = d->tmpBuffer[0];
				outR = d->tmpBuffer2[0];
				//if(d->interpValue <= 0.f) //no parameter change in progress -> no crossfade
				{
					//lfo modulation can cause pending delay times
					if(	d->timePending )
					{
						d->timePending = 0;
						Delay_setDelayTime(d, d->pendingDelayTime);
					}
				}
				//out = fourPole.process(out,sizeParameter,variationParameter*5);
			} else
			{
				Delay_calcBufferPingPong(d, 0);
				Delay_calcBufferPingPong(d, 1);

				outL = d->tmpBuffer[0] * d->interpValue + d->tmpBuffer[1] * (1.0 - d->interpValue);
				outR = d->tmpBuffer2[0] * d->interpValue + d->tmpBuffer2[1] * (1.0 - d->interpValue);
				//out = fourPole.process(out,sizeParameter,variationParameter*200);
				d->interpValue -= d->interpStep; //decrement InterpFactor toward zero


				if (d->interpValue <= 0.0)
				{
					d->oldRead = d->newRead; //update the OldParms after crossfade finished
					d->fracReadOld = d->fracReadNew;
				}
			}

			//calc tone filter
			outL = calcOnePole(&d->tone, outL);
			outR = calcOnePole(&d->tone2, outR);

			//-------------
			//left delay line
			int16_t itg = (__QADD16(fxBuffer[idx1] , (int16_t)(outL*d->feedback)));
			float val = itg/32767.f;
			if(val > 1.f) val = 1.f;
			else if(val < -1.f) val = -1.f;
			FX_BUFFER[(FX_BUFFER_SIZE>>1) + d->write] = (__fp16)val;//(itg/32767.f);

			//right delay line
			itg = (__QADD16(fxBuffer[idx2] , (int16_t)(outR*d->feedback)));
			val = itg/32767.f;
			if(val > 1.f) val = 1.f;
			else if(val < -1.f) val = -1.f;
			FX_BUFFER[d->write++] = (__fp16)val;//(itg/32767.f);
			//*signalFeedback = out;

			d->write &= FX_BUFFER_SIZE>>1;


			//*fxBuffer = out;//dryWetMixer(out,*signalAudio,d->dryWet);
			int16_t wet =  outL;
			int16_t wet2 =  outR;

			x = __PKHBT(__SSAT(fxBuffer[idx1] + __SSAT((wet - fxBuffer[idx1]) * dryWet,16),16),   __SSAT(fxBuffer[idx2] + __SSAT((wet2 - fxBuffer[idx2]) * dryWet,16),16), 16);
			//LERP dryWet
			if (channels == 2)
      {
        mixer_addStereo(stereoOut, x);
        stereoOut += 2;
      }
      else
      {
        *stereoOut += (int16_t)x;
        stereoOut += 2;
      }

			//*input1 = dryWet*out + (1-dryWet)* (*input1);

	}
}

void Delay_process(Delay *d, int16_t *fxBuffer,int32_t* outL, int32_t* outR, uint16_t size,  uint8_t channels, float dryWet)
{
	if(d->interpValue <= 0.f && !d->timePending)
	{
		Delay_processSteady(d, fxBuffer, outL, size, channels, dryWet);
		return;
	}

	int32_t x;
	int32_t* stereoOut = outL;

	for(uint8_t i=0;i<size;i++)
	{

		const uint8_t idx1 = i*2;
		const uint8_t idx2 = i*2+1;

    int16_t out;


    if(d->interpValue <= 0.f) //no parameter change in progress -> no crossfade
    {
      Delay_calcBuffer(d, 0);
      out = d->tmpBuffer[0];
      //if(d->interpValue <= 0.f) //no parameter change in progress -> no crossfade
      {
        //lfo modulation can cause pending delay times
        if(	d->timePending )
        {
          d->timePending = 0;
          Delay_setDelayTime(d, d->pendingDelayTime);
        }
      }
      //out = fourPole.process(out,sizeParameter,variationParameter*5);
    } else
    {
      Delay_calcBuffer(d, 0);
      Delay_calcBuffer(d, 1);

      out = d->tmpBuffer[0] * d->interpValue + d->tmpBuffer[1] * (1.0 - d->interpValue);
      //out = fourPole.process(out,sizeParameter,variationParameter*200);
      d->interpValue -= d->interpStep; //decrement InterpFactor toward zero


      if (d->interpValue <= 0.0)
      {
        d->oldRead = d->newRead; //update the OldParms after crossfade finished
        d->fracReadOld = d->fracReadNew;
      }
    }

    //calc tone filter
    out = calcOnePole(&d->tone, out);

    //-------------


    //we add both stereo channels together for a mono delay
    int16_t itg = (__QADD16(__QADD16(fxBuffer[idx1], fxBuffer[idx2]) , (int16_t)(out*d->feedback)));
    float val = itg/32767.f;
    if(val > 1.f) val = 1.f;
    else if(val < -1.f) val = -1.f;
    FX_BUFFER[d->write++] = (__fp16)val;//(itg/32767.f);
    //*signalFeedback = out;

    d->write &= FX_BUFFER_SIZE;


    //*fxBuffer = out;//dryWetMixer(out,*signalAudio,d->dryWet);
    int16_t wet =  out;
    int16_t wet2 =  out;

    x = __PKHBT(__SSAT(fxBuffer[idx1] + __SSAT((wet - fxBuffer[idx1]) * dryWet,16),16),   __SSAT(fxBuffer[idx2] + __SSAT((wet2 - fxBuffer[idx2]) * dryWet,16),16), 16);
    //LERP dryWet
    if (channels == 2)
    {
      mixer_addStereo(stereoOut, x);
      stereoOut += 2;
    }
    else
    {
      *stereoOut += (int16_t)x;
      stereoOut += 2;
    }

    //*input1 = dryWet*out + (1-dryWet)* (*input1);
	}
}

float interpolate(float a, float b, float x)
{
	return a*(1-x) + b*x;
}
float calcDelayTime(Delay* d, float timeCv)
{
	if(d->delayType == DELAY_NORMAL)
	{
		const float min = interpolate(LOW_MIN,HI_MIN,d->range);
		const float max = interpolate(LOW_MAX,HI_MAX,d->range);
		return interpolate(min,max,timeCv);
	}
	else
	{
		const float min = interpolate(LOW_MIN,HI_MIN,d->range);
		const float max = interpolate(LOW_MAX,HI_MAX*0.48f,d->range);
		return interpolate(min,max,timeCv);
	}

}

void Delay_setDelayTime(Delay* d, float t)
{




#if 1
	if(d->interpValue <=0)
	{
		d->delayTime = t;//rateFilter.process(t);


		//uint32_t offset = medianFilter(delayTime*SRAM_SIZE*range);
		float offset =  /*medianFilter*/(calcDelayTime(d, d->delayTime * d->range));
		//timeBuffer.write(offset);
		//offset = timeBuffer.getAverage();

		uint32_t offItg = (uint32_t)offset;
		d->fracReadNew = offset-offItg;


		//MainApplication::setLedTempo(offset/(float)(SAMPLE_RATE)*500.f);

		//newRead = medianFilter((uint32_t)(write-1-delayTime*SRAM_SIZE*range));
		d->newRead = (d->write-1-  offItg);

		//read = (uint32_t)(write-t*44100);
		if(d->delayType == DELAY_NORMAL)
		{
			d->newRead = d->newRead & (FX_BUFFER_SIZE);
		}
		else
		{
			d->newRead = d->newRead & (FX_BUFFER_SIZE>>1);
		}

		d->interpValue = 1.f;
		const float fadeSeconds = 0.01f;//100 ms
		const float fadeInSamps = REAL_FS * fadeSeconds;
		d->interpStep = 1.0f / fadeInSamps;
	}
	else
	{
		d->pendingDelayTime = t;
		d->timePending = 1;
	}
#else
	d->delayTime = t;

	d->oldRead = (uint32_t)(d->write - 1 -  (d->delayTime*d->bufferSize));
	d->oldRead = d->oldRead & (d->bufferSize);

#endif

}

//-----------------------------------------------------------------------
uint8_t Delay_noteOfTime(uint8_t time)
{
	return (time & 0x7f) * DELAY_NUM_NOTES / 128;
}
uint8_t Delay_timeOfNote(uint8_t note)
{
	return (2*note + 1) * 64 / DELAY_NUM_NOTES;
}
uint32_t Delay_noteSamples(uint8_t note, uint16_t bpm)
{
	//in 1/24 of a quarter note
	static const uint8_t length[DELAY_NUM_NOTES] = { 3, 4, 6, 8, 9, 12, 16, 18, 24 };
	if(note >= DELAY_NUM_NOTES) note = DELAY_NUM_NOTES-1;
	if(bpm == 0) bpm = 1;
	float samples = length[note] * (REAL_FS * 60.f / 24.f) / bpm;
	while(samples > FX_BUFFER_SIZE)
		samples *= 0.5f;
	return (uint32_t)(samples + 0.5f);
}
void Delay_setSyncedTime(Delay* d, uint32_t samples)
{
	d->timePending = 0;		//of the other types
	if(samples == d->syncedSamples || d->interpValue > 0.f)
		return;
	d->syncedSamples = samples;
	//read before write: the sample at write is a whole buffer old
	d->newRead = (d->write - samples) & FX_BUFFER_SIZE;
	d->fracReadNew = 0.f;
	d->interpValue = 1.f;
	d->interpStep = 1.f / (REAL_FS * 0.01f);
}
//-----------------------------------------------------------------------
#define HP_DAMPING	1.4142f		//no peak
#define DRIVE_CEILING	0.4f	//loudest echo, however high the gain in the loop is
void Delay_highPass(const Delay* d, uint32_t from, uint32_t size, float g, float drive, float (*state)[2])
{
	const float a1 = 1.f / (1.f + g * (g + HP_DAMPING));
	const float a2 = g * a1;
	const float a3 = g * a2;
	const float gain = drive * (1.f / DRIVE_CEILING);
	const uint8_t lines = d->delayType == DELAY_NORMAL || d->delayType == DELAY_SYNC ? 1 : 2;
	const uint32_t mask = lines == 2 ? FX_BUFFER_SIZE>>1 : FX_BUFFER_SIZE;
	for(uint8_t line=0;line<lines;line++)
	{
		__fp16* const buf = &FX_BUFFER[line ? mask : 0];
		float ic1 = state[line][0];
		float ic2 = state[line][1];
		uint32_t pos = from;
		for(uint32_t i=0;i<size;i++)
		{
			pos &= mask;
			const float in = buf[pos];
			const float v3 = in - ic2;
			const float v1 = a1*ic1 + a2*v3;
			const float v2 = ic2 + a2*ic1 + a3*v3;
			ic1 = 2.f*v1 - ic1;
			ic2 = 2.f*v2 - ic2;
			//x - 4/27 x^3: flat at 1.5, where it reaches 1
			float x = (in - HP_DAMPING*v1 - v2) * gain;
			if(x > 1.5f) x = 1.5f;
			else if(x < -1.5f) x = -1.5f;
			buf[pos++] = (__fp16)(DRIVE_CEILING * (x - (4.f/27.f)*x*x*x));
		}
		state[line][0] = ic1;
		state[line][1] = ic2;
	}
}
//-----------------------------------------------------------------------
void Delay_setFeedback(Delay* d, float fb)
{
	d->feedback = fb;
}
void Delay_setRange(Delay* d, float r)
{
	d->range = r;
	Delay_setDelayTime(d, d->delayTime);

}
void Delay_setFilter(Delay* d, float f)
{
	setOnePoleCoef(&d->tone, f*f);
	setOnePoleCoef(&d->tone2, f*f);
}

