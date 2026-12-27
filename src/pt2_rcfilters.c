#include <math.h>
#include "pt2_header.h"
#include "pt2_rcfilters.h"

/*
** -------------------------------------------
** Amiga RC filters (tuned for 44.1kHz+ output)
** -------------------------------------------
*/

// 1-pole 6dB/oct low-pass (3x3 linear system, solved directly)
void setupAmigaLPFilter(double audioRate, double cutOff, amigaLPFilter_t *f)
{
	// match frequencies (scaled down for low output rates so they stay below Nyquist)
	double scale = audioRate / 44100.0;
	if (scale > 1.0)
		scale = 1.0;
 
	const double f1 = 10750.0 * scale;
	const double f2 = 18750.0 * scale;
 
	const double c1 = cos((2.0 * MY_PI) * f1 / audioRate);
	const double c2 = cos((2.0 * MY_PI) * f2 / audioRate);
	const double r1 = f1 / cutOff, r2 = f2 / cutOff;
	const double t1 = 1.0 / (1.0 + r1*r1); // analog |H|^2 at f1
	const double t2 = 1.0 / (1.0 + r2*r2); // analog |H|^2 at f2
 
	/* Solve for n0, n1, d1 in:  n0 + n1*c - t*d1*c = t   at (c,t) = (1,1), (c1,t1), (c2,t2)
	** Subtracting the DC row eliminates n0:
	**   n1*(c - 1) - d1*(t*c - 1) = t - 1
	*/
	const double a11 = c1 - 1.0, a12 = -(t1*c1 - 1.0), y1 = t1 - 1.0;
	const double a21 = c2 - 1.0, a22 = -(t2*c2 - 1.0), y2 = t2 - 1.0;
	const double det = (a11 * a22) - (a12 * a21);
 
	const double n1 = ((y1 * a22) - (a12 * y2)) / det;
	const double d1 = ((a11 * y2) - (y1 * a21)) / det;
	const double n0 = 1.0 + d1 - n1; // from the DC row: n0 + n1 = 1 + d1
 
	// denominator 1 + d1*c  ~  (1 + a^2) - 2a*c   ->  d1 = -2a / (1 + a^2)
	const double k = -d1;
	const double a = (1.0 - sqrt(1.0 - k*k)) / k;
 
	// numerator n0 + n1*c  ~  g^2 * ((1 + b^2) + 2b*c)  ->  n1/n0 = 2b / (1 + b^2)
	const double m = n1 / n0;
	const double b = (fabs(m) > 1e-15) ? ((1.0 - sqrt(1.0 - m*m)) / m) : 0.0;
 
	const double g = (1.0 - a) / (1.0 + b); // unity gain at DC
 
	f->b0 = (float)g;
	f->b1 = (float)(g * b);
	f->a1 = (float)a;
}

void clearAmigaLPFilterState(amigaLPFilter_t *f)
{
	f->xL = f->xR = f->yL = f->yR = 0.0f;
}

void amigaLPFilter(amigaLPFilter_t *f, const float *in, float *out)
{
	const float yL = (f->b0 * in[0]) + (f->b1 * f->xL) + (f->a1 * f->yL);
	const float yR = (f->b0 * in[1]) + (f->b1 * f->xR) + (f->a1 * f->yR);
 
	f->xL = in[0]; f->yL = yL;
	f->xR = in[1]; f->yR = yR;
 
	out[0] = yL;
	out[1] = yR;
}

/* Matched 2nd-order low-pass (M. Vicanek, "Matched Second Order Digital Filters"):
** Poles mapped exactly (impulse invariance), zeros chosen so the magnitude
** matches the analog response at DC, at the cutoff and at Nyquist.
** Requires qFactor > 0.5 (underdamped), which holds for the Amiga LED filter.
*/
void setupAmigaLEDFilter(double audioRate, double cutOff, double qFactor, amigaLEDFilter_t *f)
{
	const double w0 = (2.0 * MY_PI) * cutOff / audioRate;
	const double zeta = 1.0 / (2.0 * qFactor);

	// poles
	const double a1 = -2.0 * exp(-zeta * w0) * cos(sqrt(1.0 - zeta*zeta) * w0);
	const double a2 = exp(-2.0 * zeta * w0);

	// zeros (magnitude match)
	const double A0 = (1.0 + a1 + a2) * (1.0 + a1 + a2);
	const double A1 = (1.0 - a1 + a2) * (1.0 - a1 + a2);
	const double A2 = -4.0 * a2;

	const double phi1 = sin(w0 * 0.5) * sin(w0 * 0.5);
	const double phi0 = 1.0 - phi1;
	const double phi2 = 4.0 * phi0 * phi1;

	const double R1 = (A0*phi0 + A1*phi1 + A2*phi2) * (qFactor * qFactor);
	const double B0 = A0;
	const double B1 = (R1 - B0*phi0) / phi1;

	const double b0 = 0.5 * (sqrt(B0) + sqrt(B1));
	const double b1 = sqrt(B0) - b0;

	f->b0 = (float)b0;
	f->b1 = (float)b1;
	f->a1 = (float)a1;
	f->a2 = (float)a2;
}

void clearAmigaLEDFilterState(amigaLEDFilter_t *f)
{
	f->xL = f->yL1 = f->yL2 = 0.0f;
	f->xR = f->yR1 = f->yR2 = 0.0f;
}

void amigaLEDFilter(amigaLEDFilter_t *f, const float *in, float *out)
{
	const float yL = (f->b0 * in[0]) + (f->b1 * f->xL) - (f->a1 * f->yL1) - (f->a2 * f->yL2);
	const float yR = (f->b0 * in[1]) + (f->b1 * f->xR) - (f->a1 * f->yR1) - (f->a2 * f->yR2);

	f->xL = in[0]; f->yL2 = f->yL1; f->yL1 = yL;
	f->xR = in[1]; f->yR2 = f->yR1; f->yR1 = yR;

	out[0] = yL;
	out[1] = yR;
}

// 1-pole 6dB/oct high-pass (pre-warped bilinear transform, exact cutoff, exact DC zero)
void setupAmigaHPFilter(double audioRate, double cutOff, amigaHPFilter_t *f)
{
	const double k = tan(MY_PI * cutOff / audioRate);

	f->b0 = (float)(1.0 / (1.0 + k));
	f->a1 = (float)((1.0 - k) / (1.0 + k));
}

void clearAmigaHPFilterState(amigaHPFilter_t *f)
{
	f->xL = f->xR = f->yL = f->yR = 0.0f;
}

void amigaHPFilter(amigaHPFilter_t *f, const float *in, float *out)
{
	const float yL = (f->b0 * (in[0] - f->xL)) + (f->a1 * f->yL);
	const float yR = (f->b0 * (in[1] - f->xR)) + (f->a1 * f->yR);

	f->xL = in[0]; f->yL = yL;
	f->xR = in[1]; f->yR = yR;

	out[0] = yL;
	out[1] = yR;
}

/*
** -------------------------------------------
** generic 1-pole RC filters for sample editor
** -------------------------------------------
*/

// 1-pole RC filter, pre-warped bilinear transform
void setupOnePoleFilter(double audioRate, double cutOff, onePoleFilter_t *f)
{
	if (cutOff >= audioRate/2.0)
		cutOff = (audioRate/2.0) - (1E-5);

	const double k = tan(MY_PI * cutOff / audioRate);

	f->b0 = (float)(1.0 / (1.0 + k));
	f->a1 = (float)((1.0 - k) / (1.0 + k));
}

void clearOnePoleFilterState(onePoleFilter_t *f)
{
	f->x = f->y = 0.0f;
}

void onePoleLPFilter(onePoleFilter_t *f, const float in, float *out)
{
	const float y = (f->b0 * in) + (f->a1 * f->y);
	f->x = in; f->y = y;
	*out = y;
}

void onePoleHPFilter(onePoleFilter_t *f, const float in, float *out)
{
	const float y = (f->b0 * (in - f->x)) + (f->a1 * f->y);
	f->x = in; f->y = y;
	*out = y;
}
