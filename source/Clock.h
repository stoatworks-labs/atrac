#pragma once

/**
	The raster's clock: seconds since the plugin's first frame, in double,
	from whatever the host hands SetTime. Copied from clamp (by way of
	standards); the repeat draws and the switch are this repo's.

	Five problems, three inherited from the fleet.

	**What unit is the host's clock in?** The FFGL header never says. Resolume
	sends milliseconds; the offline harness and oxbow send seconds. The unit is
	voted on against a steady wall clock over the first few frames (readout's
	voting, by way of cadence) and then stuck to. The harness DECLARES its
	unit, because it renders as fast as the GPU allows and there is nothing
	for the voting to measure.

	**Resolume's clock overflows a float.** It has been measured at ~499
	million ms, where a float resolves ~0.03 s -- two frames. So the
	clock is kept as an origin and an offset in double, the buffer's
	arithmetic is done in double (`Disc.cpp`) and nothing absolute ever
	reaches a shader.

	**The disc runs on elapsed time.** A delta is believed unless it is
	backwards or longer than half a second -- a scrub, a loop, a stall -- in
	which case the clock steps on by one nominal frame and carries on from
	there. The buffer sees a continuous clock either way, and a
	half-second stall does not drain it.

	**Resolume draws each instant two or more times** (preview, output,
	thumbnails), handing SetTime the same time each time. A draw whose host
	time moved by less than kRepeatSeconds is a REPEAT and changes nothing
	here: not the reading, not the vote, not the wall time the next vote is
	measured from. Before, the wall time was taken at every call, so with the
	repeats late in the frame the next instant's 16.7 ms of host time was
	measured over the sliver of wall time since the last repeat (0.7 ms
	reads 24,000, which votes for nothing) and the unit was never decided;
	and until it was, each repeat moved the wall-clock reading, so preview
	and output were drawn at different moments. More than kMaxRepeats in a
	row is a host whose clock has stopped, and then every call counts again
	until it moves (the fleet's guard). `Repeated()` says which this call
	was; the plugin draws the picture it already decoded for this instant.

	**The switch from the wall clock to the host's** used to take its step
	ACROSS the two clocks: the frame the unit was decided measured the
	host's time against the wall clock's last reading, and stepped a nominal
	frame when that was more than half a second out, or believed it -- up to
	half a second of disc -- when it was not. Now the last reading is moved
	onto the host's clock when the unit is decided, so that frame steps by
	the host's own delta. `actest --clock`.
*/
namespace atrac
{
class Clock
{
public:
	/// Advance to this frame. `hostTime` is whatever the host last handed to
	/// SetTime, or negative if it never has.
	void Update( double hostTime );

	/// Declare the host's unit instead of letting Update infer it.
	void SetScaleForTest( double scale )
	{
		clockScale = scale;
	}

	/// The offline --clock check's negative control: keep the arithmetic in
	/// float, the way an absolute host clock would be if it reached a shader.
	void SetFloatForTest( bool on )
	{
		useFloat = on;
	}

	/// Stand in for the steady clock, so `--clock` can lay draws out in wall
	/// time the way a host does. Negative: the real clock.
	void SetWallForTest( double seconds )
	{
		testWall = seconds;
	}

	/// Seconds since the first frame. Monotonic.
	double Now() const
	{
		return now;
	}

	/// True on a frame whose delta was not believed.
	bool Jumped() const
	{
		return jumped;
	}

	/// True when this Update was a repeat draw of the last instant: nothing
	/// moved.
	bool Repeated() const
	{
		return repeated;
	}

	/// True until the first Update.
	bool Fresh() const
	{
		return lastScaled < 0.0 && !started;
	}

	double ClockScale() const
	{
		return clockScale;
	}

	void Reset();

	/// Longer than this between two frames is a jump, not a frame.
	static constexpr double kMaxFrameSeconds = 0.5;
	/// What a jump advances the clock by.
	static constexpr double kNominalFrameSeconds = 1.0 / 60.0;
	/// Closer together than this on the host's clock is the same instant.
	static constexpr double kRepeatSeconds = 0.0005;
	/// More repeats in a row than this is a clock that has stopped.
	static constexpr int kMaxRepeats = 8;

private:
	double wallNow() const;

	double clockScale   = 0.0;///< 0 undecided, 1 seconds, 0.001 milliseconds
	int secondsVotes    = 0;
	int millisVotes     = 0;
	double lastRawTime  = -1.0;///< the host time of the last call that was not a repeat
	double lastWallTime = -1.0;///< the wall time of that call

	bool started      = false;
	double lastScaled = -1.0;
	double anchor     = 0.0;///< the scaled host time the current run started at
	double offset     = 0.0;///< the clock's value at that moment
	double now        = 0.0;
	bool jumped       = false;
	bool repeated     = false;
	int repeatRun     = 0;
	bool stopped      = false;///< more than kMaxRepeats in a row: every call counts until the time moves
	bool useFloat     = false;
	double testWall   = -1.0;
};

} // namespace atrac
