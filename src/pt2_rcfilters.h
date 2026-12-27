#pragma once

#include <stdint.h>
#include <stdbool.h>

typedef struct amigaLPFilter_t
{
	float b0, b1, a1;
	float xL, xR, yL, yR;
} amigaLPFilter_t;

typedef struct amigaLEDFilter_t
{
	float b0, b1, a1, a2;
	float xL, yL1, yL2;
	float xR, yR1, yR2;
} amigaLEDFilter_t;

typedef struct amigaHPFilter_t
{
	float b0, a1;
	float xL, xR, yL, yR;
} amigaHPFilter_t;

typedef struct onePoleFilter_t
{
	float b0, a1;
	float x, y;
} onePoleFilter_t;

void setupAmigaLPFilter(double audioRate, double cutOff, amigaLPFilter_t *f);
void clearAmigaLPFilterState(amigaLPFilter_t *f);
void amigaLPFilter(amigaLPFilter_t *f, const float *in, float *out);
void setupAmigaLEDFilter(double audioRate, double cutOff, double qFactor, amigaLEDFilter_t *f);
void clearAmigaLEDFilterState(amigaLEDFilter_t *f);
void amigaLEDFilter(amigaLEDFilter_t *f, const float *in, float *out);
void setupAmigaHPFilter(double audioRate, double cutOff, amigaHPFilter_t *f);
void clearAmigaHPFilterState(amigaHPFilter_t *f);
void amigaHPFilter(amigaHPFilter_t *f, const float *in, float *out);

void setupOnePoleFilter(double audioRate, double cutOff, onePoleFilter_t *f);
void clearOnePoleFilterState(onePoleFilter_t *f);
void onePoleLPFilter(onePoleFilter_t *f, const float in, float *out);
void onePoleHPFilter(onePoleFilter_t *f, const float in, float *out);
