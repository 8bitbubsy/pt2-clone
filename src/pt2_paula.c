/* Simple Paula emulator (with BLEP synthesis by aciddose).
** Limitation: The audio output frequency can't be below 31389Hz ( ceil(PAULA_PAL_CLK / 113.0) )
**
** WARNING: These functions must not be called while paulaGenerateSamples() is running!
**          If so, lock the audio first so that you're sure it's not running.
*/

#include <stdint.h>
#include <stdbool.h>
#include <string.h>
#include <math.h>
#include "pt2_header.h" // PI
#include "pt2_audio.h"
#include "pt2_paula.h"
#include "pt2_blep.h"
#include "pt2_rcfilters.h"

typedef struct voice_t
{
	volatile bool active;

	// internal registers
	bool sampleJustStarted, nextSampleStage;
	int8_t AUD_DAT[2]; // DMA data buffer
	const int8_t *location; // current location
	uint16_t lengthCounter; // current length
	int32_t sampleCounter; // how many bytes left in AUD_DAT
	float fSample; // currently held sample point (multiplied by volume)
	double dDelta, dInvDelta, dPhase, dBlepDelta, dBlepInvDelta, dBlepPhase;

	// registers modified by Paula functions
	const int8_t *storedLocation; // data pointer
	uint16_t storedLength;
	float fStoredVol;
	double dStoredDelta, dStoredInvDelta;
} paulaVoice_t;

static bool useLEDFilter, useLowpassFilter, useHighpassFilter;
static int8_t nullSample[0xFFFF*2]; // buffer for NULL data pointer
static double dPeriodToDeltaDiv, dPaulaOutputFreq;
static blep_t blep[PAULA_VOICES];
static amigaLPFilter_t filterLo;
static amigaLEDFilter_t filterLED;
static amigaHPFilter_t filterHi;
static paulaVoice_t paula[PAULA_VOICES];

void paulaSetup(double dOutputFreq, uint32_t amigaModel)
{
	ASSERT(dOutputFreq != 0.0);
	dPaulaOutputFreq = dOutputFreq;
	dPeriodToDeltaDiv = PAULA_PAL_CLK / dPaulaOutputFreq;

	clearBlepState();

	useLowpassFilter = useHighpassFilter = true;
	clearAmigaLPFilterState(&filterLo);
	clearAmigaHPFilterState(&filterHi);
	clearAmigaLEDFilterState(&filterLED);

	/*
	** Amiga 500/1200 filters
	**
	** RC values for Amiga 500 (rev 6A):
	** - 1-pole (6dB/oct) RC low-pass: R=360 ohm, C=0.1uF
	** - 2-pole (12dB/oct) Sallen-Key low-pass ("LED"): R1/R2=10k ohm, C1=6800pF, C2=3900pF
	** - 1-pole (6dB/oct) RC high-pass: R=1390 ohm (1000+390), C=22.33uF (22+0.33)
	**
	** RC values for Amiga 1200 (rev 1D4):
	** - 1-pole (6dB/oct) RC low-pass: R=680 ohm, C=6800pF
	** - 2-pole (12dB/oct) Sallen-Key low-pass ("LED"): R1/R2=10k ohm, C1=6800pF, C2=3900pF
	** - 1-pole (6dB/oct) RC high-pass: R=1360 ohm (1000+360), C=22uF
	*/
	double R, C, R1, R2, C1, C2, cutoff, qfactor;

	if (amigaModel == MODEL_A1200)
	{
		// Amiga 1200 rev 1D4

		/* Don't handle the A1200 low-pass filter since its cutoff
		** is well above human hearable range anyway (~34.4kHz).
		** We don't do volume PWM, so we have nothing we need to
		** filter away.
		*/
		useLowpassFilter = false;

		// A1200 1-pole (6dB/oct) RC high-pass filter:
		R = 1360.0; // R324 (1K ohm resistor) + R325 (360 ohm resistor)
		C = 2.2e-5; // C334 (22uF capacitor)
		cutoff = 1.0 / ((2.0 * MY_PI) * R * C); // ~5.319Hz
		setupAmigaHPFilter(dPaulaOutputFreq, cutoff, &filterHi);
	}
	else
	{
		// Amiga 500 rev 6A

		// A500 1-pole (6dB/oct) RC low-pass filter:
		R = 360.0; // R321 (360 ohm)
		C = 1e-7;  // C321 (0.1uF)
		cutoff = 1.0 / ((2.0 * MY_PI) * R * C); // ~4420.971Hz
		setupAmigaLPFilter(dPaulaOutputFreq, cutoff, &filterLo);

		// A500 1-pole (6dB/oct) RC high-pass filter:
		R = 1390.0;   // R324 (1K ohm) + R325 (390 ohm)
		C = 2.233e-5; // C334 (22uF) + C335 (0.33uF)
		cutoff = 1.0 / ((2.0 * MY_PI) * R * C); // ~5.128Hz
		setupAmigaHPFilter(dPaulaOutputFreq, cutoff, &filterHi);
	}

	// 2-pole (12dB/oct) Sallen-Key low-pass filter ("LED" filter, same values on A500/A1200):
	R1 = 10000.0; // R322 (10K ohm)
	R2 = 10000.0; // R323 (10K ohm)
	C1 = 6.8e-9;  // C322 (6800pF)
	C2 = 3.9e-9;  // C323 (3900pF)
	cutoff = 1.0 / ((2.0 * MY_PI) * sqrt(R1 * R2 * C1 * C2)); // ~3090.533Hz
	qfactor = sqrt(R1 * R2 * C1 * C2) / (C2 * (R1 + R2)); // ~0.660225
	setupAmigaLEDFilter(dPaulaOutputFreq, cutoff, qfactor, &filterLED);
}

void paulaDisableFilters(void) // disables low-pass/high-pass filter ("LED" filter is kept)
{
	useHighpassFilter = false;
	useLowpassFilter = false;
}

int8_t *paulaGetNullSamplePtr(void)
{
	return nullSample;
}

static inline void refetchPeriod(paulaVoice_t *v) // Paula stage
{
	v->dBlepPhase = v->dPhase;
	v->dBlepDelta = v->dDelta;
	v->dBlepInvDelta = v->dInvDelta;

	// Paula only updates period (delta) during period refetching (this stage)
	v->dDelta = v->dStoredDelta;
	v->dInvDelta = v->dStoredInvDelta;

	v->nextSampleStage = true;
}

static inline void nextSample(paulaVoice_t *v, blep_t *b) // Paula stage
{
	if (v->sampleCounter == 0)
	{
		// it's time to read new samples from DMA

		// don't update AUD_LEN/AUD_LC yet on DMA trigger
		if (!v->sampleJustStarted)
		{
			if (--v->lengthCounter == 0)
			{
				v->lengthCounter = v->storedLength;
				v->location = v->storedLocation;
			}
		}

		v->sampleJustStarted = false;

		// fill DMA data buffer
		v->AUD_DAT[0] = *v->location++;
		v->AUD_DAT[1] = *v->location++;
		v->sampleCounter = 2;
	}

	/* Pre-compute current sample point.
	** Output volume is only read from AUDxVOL at this stage,
	** and we don't emulate volume PWM anyway, so we can
	** pre-multiply by volume here.
	*/
	const int32_t sample = v->AUD_DAT[0];
	v->fSample = sample * v->fStoredVol; // -128..127 * 0.0f .. 1.0f

	// fill BLEP buffer if the new sample differs from the old one
	if (v->fSample != b->fLastValue)
	{
		if (v->dBlepDelta > v->dBlepPhase) // also checks if v->dBlepDelta > 0.0
		{
			const double dBlepOffset = v->dBlepPhase * v->dBlepInvDelta; // same as: dBlepPhase / dBlepDelta
			blepAdd(b, dBlepOffset, b->fLastValue - v->fSample);
		}

		b->fLastValue = v->fSample;
	}

	// progress AUD_DAT buffer
	v->AUD_DAT[0] = v->AUD_DAT[1];
	v->sampleCounter--;
}

static void audxper(int32_t ch, uint16_t period)
{
	paulaVoice_t *v = &paula[ch];

	int32_t realPeriod = period;
	if (realPeriod == 0)
		realPeriod = 65536; // On Amiga: period 0 = period 65536 (1+65535)
	else if (realPeriod < 113)
		realPeriod = 113; // close to what happens on real Amiga (and low-limit needed for BLEP synthesis)

	// these are to be read on the next sampling step (or on DMA trigger)
	v->dStoredDelta = dPeriodToDeltaDiv / (double)realPeriod;
	v->dStoredInvDelta = 1.0 / v->dStoredDelta; // to prevent division in inner mixing loop (BLEP)

	// BLEP synthesis edge-case
	if (v->dBlepDelta == 0.0)
	{
		v->dBlepDelta = v->dDelta;
		v->dBlepInvDelta = v->dInvDelta;
	}
}

static void audxvol(int32_t ch, uint16_t vol)
{
	int32_t useVol = vol & 127;
	if (useVol > 64)
		useVol = 64;

	// multiplying sample point by this also scales the sample from -128..127 -> -1.000 .. ~0.992
	paula[ch].fStoredVol = (float)useVol * (float)(1.0 / (128.0 * 64.0));
}

static void audxlen(int32_t ch, uint16_t len)
{
	paula[ch].storedLength = len;
}

static void audxdat(int32_t ch, const int8_t *src)
{
	if (src == NULL)
		src = nullSample;

	paula[ch].storedLocation = src;
}

static void startDMA(int32_t ch)
{
	paulaVoice_t *v = &paula[ch];

	if (v->storedLocation == NULL)
		v->storedLocation = nullSample;

	// immediately update these
	v->location = v->storedLocation;
	v->lengthCounter = v->storedLength;

	// make Paula fetch new samples immediately
	v->sampleCounter = 0;
	v->sampleJustStarted = true;
	refetchPeriod(v);

	// kludge: must be cleared *after* refetchPeriod()
	v->dPhase = 0.0;

	v->active = true;
}

static void stopDMA(int32_t ch)
{
	paula[ch].active = false;
}

void paulaWriteByte(uint32_t address, uint8_t data8)
{
	if (address == 0)
		return;

	switch (address)
	{
		// CIA-A ("LED" filter control only)
		case 0xBFE001:
		{
			const bool oldLedFilterState = useLEDFilter;

			useLEDFilter = !!(data8 & 2);
			if (useLEDFilter != oldLedFilterState)
				clearAmigaLEDFilterState(&filterLED);
		}
		break;

		default:
			return;
	}
}

void paulaWriteWord(uint32_t address, uint16_t data16)
{
	if (address == 0)
		return;

	switch (address)
	{
		// DMACON
		case 0xDFF096:
		{
			if (data16 & 0x8000)
			{
				// set
				if (data16 & 1) startDMA(0);
				if (data16 & 2) startDMA(1);
				if (data16 & 4) startDMA(2);
				if (data16 & 8) startDMA(3);
			}
			else
			{
				// clear
				if (data16 & 1) stopDMA(0);
				if (data16 & 2) stopDMA(1);
				if (data16 & 4) stopDMA(2);
				if (data16 & 8) stopDMA(3);
			}
		}
		break;

		// AUDxLEN
		case 0xDFF0A4: audxlen(0, data16); break;
		case 0xDFF0B4: audxlen(1, data16); break;
		case 0xDFF0C4: audxlen(2, data16); break;
		case 0xDFF0D4: audxlen(3, data16); break;

		// AUDxPER
		case 0xDFF0A6: audxper(0, data16); break;
		case 0xDFF0B6: audxper(1, data16); break;
		case 0xDFF0C6: audxper(2, data16); break;
		case 0xDFF0D6: audxper(3, data16); break;

		// AUDxVOL
		case 0xDFF0A8: audxvol(0, data16); break;
		case 0xDFF0B8: audxvol(1, data16); break;
		case 0xDFF0C8: audxvol(2, data16); break;
		case 0xDFF0D8: audxvol(3, data16); break;

		default:
			return;
	}
}

void paulaWritePtr(uint32_t address, const int8_t *ptr)
{
	if (address == 0)
		return;

	switch (address)
	{
		// AUDxDAT
		case 0xDFF0A0: audxdat(0, ptr); break;
		case 0xDFF0B0: audxdat(1, ptr); break;
		case 0xDFF0C0: audxdat(2, ptr); break;
		case 0xDFF0D0: audxdat(3, ptr); break;

		default:
			return;
	}
}

void clearBlepState(void)
{
	memset(blep, 0, sizeof (blep));
}

// output is -4.00 .. 3.97 (can be louder because of high-pass filter)
void paulaGenerateSamples(float *fOutL, float *fOutR, int32_t numSamples)
{
	float *fMixBufSelect[PAULA_VOICES];

	if (numSamples <= 0)
		return;

	fMixBufSelect[0] = fOutL;
	fMixBufSelect[1] = fOutR;
	fMixBufSelect[2] = fOutR;
	fMixBufSelect[3] = fOutL;

	// clear mix buffer block
	memset(fOutL, 0, numSamples * sizeof (float));
	memset(fOutR, 0, numSamples * sizeof (float));

	// mix samples

	paulaVoice_t *v = paula;
	blep_t *b = blep;

	for (int32_t i = 0; i < PAULA_VOICES; i++, v++, b++)
	{
		if (!v->active || v->location == NULL || v->storedLocation == NULL)
			continue;

		float *fMixBuffer = fMixBufSelect[i]; // what output channel to mix into (L, R, R, L)
		for (int32_t j = 0; j < numSamples; j++)
		{
			if (v->nextSampleStage)
			{
				v->nextSampleStage = false;
				nextSample(v, b);
			}

			float fSample = v->fSample; // current sample, pre-multiplied by vol, scaled to -1.0 .. 0.992
			if (b->samplesLeft > 0)
				fSample = blepRun(b, fSample);

			fMixBuffer[j] += fSample;

			v->dPhase += v->dDelta;
			if (v->dPhase >= 1.0)
			{
				v->dPhase -= 1.0;
				refetchPeriod(v);
			}
		}
	}

	// apply Amiga filters
	for (int32_t i = 0; i < numSamples; i++)
	{
		float fOut[2];

		fOut[0] = fOutL[i];
		fOut[1] = fOutR[i];

		if (useLowpassFilter)
			amigaLPFilter(&filterLo, fOut, fOut);

		if (useLEDFilter)
			amigaLEDFilter(&filterLED, fOut, fOut);

		if (useHighpassFilter)
			amigaHPFilter(&filterHi, fOut, fOut);

		fOutL[i] = fOut[0];
		fOutR[i] = fOut[1];
	}
}
