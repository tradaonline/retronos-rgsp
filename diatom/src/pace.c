/* The frame loop's rule for a late turn at 1x, and how long a push waits
 * for room: see pace.h. */
#include "pace.h"

#include <math.h>

double pace_room_us(size_t queued, size_t n, int capacity, double rate)
{
	double over = (double)queued + (double)n - (double)capacity;

	if (capacity <= 0 || rate <= 0 || over <= 0) return 0;
	return over * 1e6 / rate;
}

double pace_lock_ratio(double refresh_hz, double core_fps)
{
	double r;

	if (refresh_hz <= 0 || core_fps <= 0) return 0;
	r = refresh_hz / core_fps;
	return r >= 1 - PACE_LOCK_MAX && r <= 1 + PACE_LOCK_MAX ? r : 0;
}

double pace_phase_step(double start_us, double vblank_us, double period_us,
                       double target_us, double gain, double max_us)
{
	double phase, err, step;

	if (period_us <= 0) return 0;
	phase = fmod(start_us - vblank_us, period_us);
	if (phase < 0) phase += period_us;
	err = phase - target_us;
	if (err > period_us / 2) err -= period_us;
	if (err <= -period_us / 2) err += period_us;
	step = -err * gain;
	if (step > max_us) step = max_us;
	if (step < -max_us) step = -max_us;
	return step;
}

pace_late pace_when_late(double late_us, double frame_us, double depth_us,
                         double *keep_us)
{
	*keep_us = late_us;
	if (late_us > frame_us * 4.0) {
		*keep_us = 0.0;
		return PACE_RESYNC;
	}
	if (depth_us <= 0.0 || late_us <= depth_us) return PACE_KEEP;
	*keep_us = depth_us;
	return PACE_CAUGHT_UP;
}

void pace_even_reset(pace_even *e)
{
	e->gap = 0;
	e->same = 0;
	e->since = 0;
	e->pic_us = 0.0;
	e->on = false;
}

void pace_even_note(pace_even *e, bool pic, double cost_us, double period_us)
{
	if (period_us <= 0.0) return;
	e->since++;
	if (pic) {
		double v = cost_us > period_us * PACE_EVEN_CAP ? period_us * PACE_EVEN_CAP : cost_us;
		if (v < 0.0) v = 0.0;
		e->pic_us = e->pic_us <= 0.0 ? v
		          : e->pic_us + (v - e->pic_us) * (v > e->pic_us ? 0.30 : 0.05);
		if (e->since == e->gap) {
			if (e->same < PACE_EVEN_STEADY) e->same++;
		} else {
			e->gap = e->since;
			e->same = 0;
		}
		e->since = 0;
	} else if (e->since >= PACE_EVEN_GAP_MAX) {
		e->same = 0;
	}
	if (e->same == 0 || e->pic_us < period_us * PACE_EVEN_LIGHT)
		e->on = false;
	else if (!e->on && pic && e->same >= PACE_EVEN_STEADY &&
	         e->gap >= 2 && e->gap <= PACE_EVEN_GAP_MAX &&
	         e->pic_us > period_us * PACE_EVEN_HEAVY)
		e->on = true;
}

int pace_even_batch(const pace_even *e)
{
	return e->on && e->gap >= 2 && e->gap <= PACE_EVEN_GAP_MAX ? e->gap : 1;
}
