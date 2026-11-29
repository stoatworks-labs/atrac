#include "Clock.h"

#include <chrono>

namespace atrac
{
namespace
{
/// Frames that must agree before the host's clock unit is settled.
constexpr int kClockVotes = 4;

double wallSeconds()
{
	using namespace std::chrono;
	static const steady_clock::time_point start = steady_clock::now();
	return duration_cast< duration< double > >( steady_clock::now() - start ).count();
}
} // namespace

double Clock::wallNow() const
{
	return testWall >= 0.0 ? testWall : wallSeconds();
}

void Clock::Update( double hostTime )
{
	jumped   = false;
	repeated = false;

	//A repeat draw of the instant already drawn: the host's time has not
	//moved (in its own unit once that is known; in seconds, the stricter
	//reading, before). Nothing here moves either -- not the reading, not
	//the vote, not the wall time the next vote is measured from -- unless
	//the run is longer than any host's repeats, which is a stopped clock,
	//and then every call counts again until the time moves.
	if( started && hostTime >= 0.0 && lastRawTime >= 0.0 )
	{
		const double step = ( hostTime - lastRawTime ) * ( clockScale != 0.0 ? clockScale : 1.0 );
		if( step >= 0.0 && step < kRepeatSeconds )
		{
			if( !stopped && ++repeatRun <= kMaxRepeats )
			{
				repeated = true;
				return;
			}
			stopped = true;
		}
		else
		{
			repeatRun = 0;
			stopped   = false;
		}
	}

	const double wall = wallNow();
	double scaled     = wall;
	bool decided      = false;
	double previous   = lastRawTime;

	if( hostTime >= 0.0 )
	{
		//The voting: the ratio of the host's delta to a steady clock's names
		//the unit outright, and nothing plausible sits between ~1 and ~1000.
		//Both are measured from the last call that was not a repeat, so the
		//wall time is the instant's and not a repeat's sliver of it.
		if( clockScale == 0.0 && lastRawTime >= 0.0 && lastWallTime >= 0.0 )
		{
			const double hostDelta = hostTime - lastRawTime;
			const double wallDelta = wall - lastWallTime;
			if( hostDelta > 0.0 && wallDelta >= 0.0005 )
			{
				const double ratio = hostDelta / wallDelta;
				if( ratio > 0.1 && ratio < 10.0 )
					++secondsVotes;
				else if( ratio > 100.0 && ratio < 10000.0 )
					++millisVotes;
				if( secondsVotes >= kClockVotes || millisVotes >= kClockVotes )
				{
					clockScale = millisVotes > secondsVotes ? 0.001 : 1.0;
					decided    = true;
				}
			}
		}
		lastRawTime  = hostTime;
		lastWallTime = wall;

		//Until the unit is settled, run on the wall clock: wrong in origin,
		//right in rate.
		if( clockScale != 0.0 )
			scaled = useFloat ? static_cast< double >( static_cast< float >( hostTime ) * static_cast< float >( clockScale ) )
			                  : hostTime * clockScale;
	}

	if( !started )
	{
		started    = true;
		anchor     = scaled;
		offset     = 0.0;
		now        = 0.0;
		lastScaled = scaled;
		return;
	}

	//The frame the unit is decided: move the last reading onto the host's
	//clock, so this frame steps by the host's own delta rather than across
	//the two clocks (wall then host), which is either a nominal frame or, if
	//the two happened to sit within half a second, a step of up to half a
	//second.
	if( decided && previous >= 0.0 )
	{
		lastScaled = useFloat ? static_cast< double >( static_cast< float >( previous ) * static_cast< float >( clockScale ) )
		                      : previous * clockScale;
		anchor     = lastScaled;
		offset     = now;
	}

	const double delta = scaled - lastScaled;
	if( delta < 0.0 || delta > kMaxFrameSeconds )
	{
		//A scrub, a loop or a stall. Step on by one nominal frame and
		//measure from here.
		jumped = true;
		offset = now + kNominalFrameSeconds;
		anchor = scaled;
		now    = offset;
	}
	else if( useFloat )
		now = static_cast< double >( static_cast< float >( offset ) + ( static_cast< float >( scaled ) - static_cast< float >( anchor ) ) );
	else
		//Origin and offset rather than a running sum of deltas: the sum
		//would carry every delta's rounding forever, this carries one.
		now = offset + ( scaled - anchor );

	lastScaled = scaled;
}

void Clock::Reset()
{
	started    = false;
	lastScaled = -1.0;
	anchor     = 0.0;
	offset     = 0.0;
	now        = 0.0;
	jumped     = false;
	repeated   = false;
	repeatRun  = 0;
	stopped    = false;
	//clockScale survives: the host has not changed.
}

} // namespace atrac
