// The checks. Included by main.cpp after the plumbing; not a translation unit
// of its own. Everything a check compares against is STATED here.

namespace
{
//---------------------------------------------------------------------------
// The stated 1-D lapped transform, in double, with per-boundary overlaps:
// the rule the shaders implement, written independently of them. Used by
// --tables to prove the arithmetic reconstructs (TDAC through a mixture of
// long and short blocks) before any GPU is involved, and by --masking to
// synthesise a picture out of basis functions.
//---------------------------------------------------------------------------
struct Block1D
{
	int s, M, Ll, Lr, col;
};

/// The blocks along an axis of `cells` cells of N, given each cell's mode.
std::vector< Block1D > statedBlocks( int N, const std::vector< bool >& isShort )
{
	const int cells = static_cast< int >( isShort.size() );
	const int Q     = N / 4;
	std::vector< Block1D > out;
	for( int b = 0; b < cells; ++b )
	{
		const bool sh  = isShort[ b ];
		const bool shL = b > 0 && isShort[ b - 1 ];
		const bool shR = b + 1 < cells && isShort[ b + 1 ];
		if( !sh )
			out.push_back( { b * N, N, b == 0 ? 0 : ( shL ? Q : N ), b == cells - 1 ? 0 : ( shR ? Q : N ), b * N } );
		else
			for( int sub = 0; sub < 4; ++sub )
				out.push_back( { b * N + sub * Q, Q, sub > 0 ? Q : ( b == 0 ? 0 : Q ), sub < 3 ? Q : ( b == cells - 1 ? 0 : Q ), b * N + sub * Q } );
	}
	return out;
}

double statedWindow( int n, const Block1D& blk )
{
	const int p = n - blk.M / 2;
	if( p < -blk.Ll / 2 || p >= blk.M + blk.Lr / 2 )
		return 0.0;
	if( p < blk.Ll / 2 )
		return statedRamp( p + blk.Ll / 2, blk.Ll );
	if( p >= blk.M - blk.Lr / 2 )
		return statedRamp( blk.M + blk.Lr / 2 - 1 - p, blk.Lr );
	return 1.0;
}

/// Forward: `x` has cells x N samples (padded); returns the same number of
/// coefficients, block by block.
std::vector< double > statedForward( const std::vector< double >& x, int N, const std::vector< bool >& isShort )
{
	const std::vector< Block1D > blocks = statedBlocks( N, isShort );
	std::vector< double > X( x.size(), 0.0 );
	const int L = static_cast< int >( x.size() );
	for( const Block1D& blk : blocks )
		for( int k = 0; k < blk.M; ++k )
		{
			double acc = 0.0;
			for( int n = 0; n < 2 * blk.M; ++n )
			{
				const int pos = std::clamp( blk.s - blk.M / 2 + n, 0, L - 1 );
				acc += statedWindow( n, blk ) * statedBasis( n, k, blk.M ) * x[ pos ];
			}
			X[ blk.col + k ] = acc;
		}
	return X;
}

std::vector< double > statedInverse( const std::vector< double >& X, int N, const std::vector< bool >& isShort )
{
	const std::vector< Block1D > blocks = statedBlocks( N, isShort );
	std::vector< double > y( X.size(), 0.0 );
	const int L = static_cast< int >( X.size() );
	for( const Block1D& blk : blocks )
		for( int n = 0; n < 2 * blk.M; ++n )
		{
			const int pos  = blk.s - blk.M / 2 + n;
			const double w = statedWindow( n, blk );
			if( w == 0.0 || pos < 0 || pos >= L )
				continue;
			double acc = 0.0;
			for( int k = 0; k < blk.M; ++k )
				acc += statedBasis( n, k, blk.M ) * X[ blk.col + k ];
			y[ pos ] += w * acc;
		}
	return y;
}

//---------------------------------------------------------------------------
// --tables: the plugin's tables and laws against the statements. No GL.
//---------------------------------------------------------------------------
int runTables( bool quiet = false )
{
	int failures = 0;

	//The BFU rule, for every block size the plugin can use.
	for( int M : { 2, 4, 8, 16, 32 } )
	{
		const std::vector< int > stated = statedEdges( M );
		const std::vector< int > plugin = codec::BfuEdges( M );
		bool same                       = stated == plugin && codec::BfuCount( M ) == statedBfuCount( M );
		int total                       = 0;
		for( int j = 0; j < statedBfuCount( M ); ++j )
		{
			same &= codec::BfuCoefficients( M, j ) == statedBfuCoefficients( M, j );
			total += codec::BfuCoefficients( M, j );
		}
		for( int d = 0; d < 2 * M - 1; ++d )
			same &= codec::BfuOfDiagonal( M, d ) == statedBfuOf( M, d );
		failures += report( same && total == M * M, quiet, "tables: M=%2d has %2d BFUs partitioning %d coefficients, edges as stated", M,
		                    codec::BfuCount( M ), total );
	}

	//The scale-factor law and the lookup.
	{
		double worst = 0.0;
		for( int i = 0; i < codec::kScaleFactors; ++i )
			worst = std::max( worst, std::fabs( codec::ScaleFactor( i ) / statedScaleFactor( i ) - 1.0 ) );
		bool lookup = true;
		for( int t = 0; t < 400; ++t )
		{
			const double peak = std::pow( 2.0, -6.0 + 23.0 * t / 399.0 ) * ( 1.0 + 0.001 * ( t % 7 ) );
			int stated        = 63;
			for( int i = 0; i < 64; ++i )
				if( statedScaleFactor( i ) >= peak )
				{
					stated = i;
					break;
				}
			lookup &= codec::ScaleFactorIndex( peak ) == stated;
		}
		failures += report( worst < 1e-12 && lookup, quiet, "tables: 64 scale factors 2^((i-15)/3) (worst %.1e), lookup is the smallest not below the peak",
		                    worst );
	}

	//The ramps satisfy Princen-Bradley, and the plugin's basis is the stated one.
	{
		double worstPb = 0.0, worstBasis = 0.0;
		for( int L : { 2, 4, 8, 16, 32 } )
		{
			const std::vector< double > w = codec::Ramp( L );
			for( int j = 0; j < L; ++j )
			{
				worstPb = std::max( worstPb, std::fabs( w[ j ] * w[ j ] + w[ L - 1 - j ] * w[ L - 1 - j ] - 1.0 ) );
				worstPb = std::max( worstPb, std::fabs( w[ j ] - statedRamp( j, L ) ) );
			}
		}
		for( int M : { 2, 4, 8, 16, 32 } )
		{
			const std::vector< double > b = codec::Basis( M );
			for( int n = 0; n < 2 * M; ++n )
				for( int k = 0; k < M; ++k )
					worstBasis = std::max( worstBasis, std::fabs( b[ static_cast< size_t >( n ) * M + k ] - statedBasis( n, k, M ) ) );
		}
		failures += report( worstPb < 1e-12 && worstBasis < 1e-12, quiet, "tables: ramps are Princen-Bradley (worst %.1e), basis as stated (worst %.1e)", worstPb,
		                    worstBasis );
	}

	//The stated transform reconstructs through a mixture of long and short
	//blocks, in double: the arithmetic behind --tdac, with no GPU in it.
	{
		double worst = 0.0;
		for( int N : { 8, 16, 32 } )
		{
			const std::vector< bool > modes = { false, true, false, false, true, true, false };
			std::vector< double > x( modes.size() * N );
			for( size_t i = 0; i < x.size(); ++i )
				x[ i ] = hash01( 11u, static_cast< uint32_t >( i ), static_cast< uint32_t >( N ) ) - 0.5;
			const std::vector< double > y = statedInverse( statedForward( x, N, modes ), N, modes );
			for( size_t i = 0; i < x.size(); ++i )
				worst = std::max( worst, std::fabs( y[ i ] - x[ i ] ) );
		}
		failures += report( worst < 1e-12, quiet, "tables: the stated lapped transform reconstructs through long/short mixtures in double (worst %.1e)", worst );
	}

	//A rectangular window does not: the offline half of the tdac negative.
	{
		double worst = 0.0;
		const int N  = 16;
		const std::vector< bool > modes = { false, false, false };
		std::vector< double > x( modes.size() * N );
		for( size_t i = 0; i < x.size(); ++i )
			x[ i ] = hash01( 12u, static_cast< uint32_t >( i ), 0u ) - 0.5;
		//The same transform with every window value forced to 1.
		const std::vector< Block1D > blocks = statedBlocks( N, modes );
		std::vector< double > X( x.size(), 0.0 ), y( x.size(), 0.0 );
		for( const Block1D& blk : blocks )
			for( int k = 0; k < blk.M; ++k )
			{
				double acc = 0.0;
				for( int n = 0; n < 2 * blk.M; ++n )
					acc += statedBasis( n, k, blk.M ) * x[ std::clamp( blk.s - blk.M / 2 + n, 0, static_cast< int >( x.size() ) - 1 ) ];
				X[ blk.col + k ] = acc;
			}
		for( const Block1D& blk : blocks )
			for( int n = 0; n < 2 * blk.M; ++n )
			{
				const int pos = blk.s - blk.M / 2 + n;
				if( pos < 0 || pos >= static_cast< int >( x.size() ) )
					continue;
				double acc = 0.0;
				for( int k = 0; k < blk.M; ++k )
					acc += statedBasis( n, k, blk.M ) * X[ blk.col + k ];
				y[ pos ] += acc;
			}
		for( size_t i = 0; i < x.size(); ++i )
			worst = std::max( worst, std::fabs( y[ i ] - x[ i ] ) );
		failures += report( worst > 0.05, quiet, "tables: with a rectangular window the aliasing does not cancel (worst %.3f, expected order 0.1)", worst );
	}

	//The control laws.
	{
		double worst = 0.0;
		for( int t = 0; t <= 10; ++t )
		{
			const float v = t / 10.0f;
			worst         = std::max( worst, std::fabs( atrac::controls::BitsPerPixel( v ) / statedBpp( v ) - 1.0 ) );
			worst         = std::max( worst, std::fabs( atrac::controls::BufferSeconds( v ) - statedBuffer( v ) ) );
			worst         = std::max( worst, std::fabs( atrac::controls::ReadSpeed( v ) - statedReadSpeed( v ) ) );
			worst         = std::max( worst, std::fabs( atrac::controls::KnockSeconds( v ) / statedKnock( v ) - 1.0 ) );
			worst         = std::max( worst, std::fabs( atrac::controls::KnockMargin( v ) - statedMargin( v ) ) );
			worst         = std::max( worst, std::fabs( codec::MaskingOffsetDb( v ) - statedMaskingOffsetDb( v ) ) );
			worst         = std::max( worst, std::fabs( atrac::controls::RestartLevel( 10.0 * v ) - statedRestart( 10.0 * v ) ) );
		}
		bool sizes = codec::BlockSizeOf( 0 ) == 8 && codec::BlockSizeOf( 1 ) == 16 && codec::BlockSizeOf( 2 ) == 32;
		failures += report( worst < 1e-12 && sizes, quiet, "tables: control laws as stated (worst %.1e); Block Size is 8, 16, 32", worst );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --names
//---------------------------------------------------------------------------
int runNames( bool quiet = false )
{
	Atrac plugin;
	std::set< std::string > seen;
	int bad = 0;
	for( const NamedParameter& p : listParameters( plugin ) )
		if( p.name.size() > 16 || !seen.insert( p.name ).second )
			++bad;

	//The name the host reads: plugMain's info block, 16 bytes, not
	//null-terminated.
	const FFMixed info            = plugMain( FF_GET_INFO, FFMixed{ 0 }, 0 );
	const PluginInfoStruct* block = static_cast< const PluginInfoStruct* >( info.PointerValue );
	std::string name, id;
	if( block )
	{
		name.assign( block->PluginName, strnlen( block->PluginName, 16 ) );
		id.assign( block->PluginUniqueID, 4 );
	}
	return report( bad == 0 && name == "SW Atrac" && id == "AC01" && block && block->PluginType == FF_EFFECT, quiet,
	               "names: %zu parameters, unique and within 16 characters; the host reads '%s' / %s / %s", seen.size(), name.c_str(),
	               id.c_str(), block && block->PluginType == FF_EFFECT ? "effect" : "not an effect" );
}

//---------------------------------------------------------------------------
// The disc's closed form, stated. A knock at t0 of length L on a buffer of
// B seconds, full, read at r: playback breaks iff L > B, at t0 + B; it
// resumes when the read (back at t0 + L) has refilled to the restart level
// R = B / 4 at rate r: t0 + L + R / r. A knock landing on a buffer holding
// `level` breaks iff L > level, at t0 + level.
//---------------------------------------------------------------------------
struct Closed
{
	bool breaks;
	double muteAt;
	double resumeAt;
};

Closed closedForm( double level, double B, double r, double L, double t0 )
{
	Closed c;
	c.breaks   = L > level;
	c.muteAt   = t0 + level;
	c.resumeAt = t0 + L + statedRestart( B ) / r;
	return c;
}

//---------------------------------------------------------------------------
// --skipmodel: the plugin's Buffer, stepped a frame at a time, against the
// closed form. No GL. The tolerance is one frame: time arrives a frame at a
// time, so every event lands on the frame after it happened.
//---------------------------------------------------------------------------
int runSkipModel( int perturb = 0, bool quiet = false )
{
	int failures     = 0;
	const double fps = 60.0;
	const int k0     = 30;
	struct Case
	{
		double B, r, L;
	};
	const Case cases[] = {
		{ 0.5, 2.0, 1.0 },   { 0.5, 2.0, 0.25 }, { 0.5, 4.0, 1.0 }, { 2.0, 1.5, 2.5 }, { 2.0, 1.5, 1.5 },
		{ 2.0, 4.0, 4.0 },   { 0.0, 2.0, 0.5 },  { 5.0, 2.0, 5.5 },
	};
	for( const Case& c : cases )
	{
		atrac::disc::Settings s;
		s.bufferSeconds = c.B;
		s.readSpeed     = c.r;
		s.knockSeconds  = c.L;
		s.restartLevel  = 0.25 * c.B;
		s.perturb       = perturb;
		atrac::disc::Buffer buffer;
		buffer.Reset( c.B );
		int firstMuted = -1, firstResumed = -1;
		const int frames = static_cast< int >( ( k0 / fps + c.L + c.B + 3.0 ) * fps );
		for( int k = 1; k <= frames; ++k )
		{
			buffer.Step( 1.0 / fps, k == k0, s );
			if( buffer.Muted() && firstMuted < 0 )
				firstMuted = k;
			if( firstMuted >= 0 && !buffer.Muted() && firstResumed < 0 )
				firstResumed = k;
		}
		const Closed expect = closedForm( c.B, c.B, c.r, c.L, k0 / fps );
		bool ok             = true;
		char detail[ 160 ];
		if( !expect.breaks )
		{
			ok = firstMuted < 0;
			std::snprintf( detail, sizeof detail, "never breaks: %s", firstMuted < 0 ? "held nothing" : "BROKE" );
		}
		else
		{
			const double muteFrame   = expect.muteAt * fps;
			const double resumeFrame = expect.resumeAt * fps;
			ok = firstMuted >= 0 && firstResumed >= 0 && std::fabs( firstMuted - muteFrame ) <= 1.0
			     && std::fabs( firstResumed - resumeFrame ) <= 1.0;
			std::snprintf( detail, sizeof detail, "mute at frame %d (closed form %.2f), resume at %d (closed form %.2f)", firstMuted, muteFrame,
			               firstResumed, resumeFrame );
		}
		failures += report( ok, quiet, "skipmodel: B=%.1f s r=%.1fx L=%.2f s: %s", c.B, c.r, c.L, detail );
	}

	//A second knock on a part-filled buffer: after a resume the buffer holds
	//R and fills at r - 1 while playing; a knock k frames later breaks after
	//R + ( r - 1 ) k / fps seconds.
	{
		const double B = 1.0, r = 2.0, L1 = 1.5, L2 = 1.0;
		atrac::disc::Settings s;
		s.bufferSeconds = B;
		s.readSpeed     = r;
		s.knockSeconds  = L1;
		s.restartLevel  = 0.25 * B;
		s.perturb       = perturb;
		atrac::disc::Buffer buffer;
		buffer.Reset( B );
		const Closed first    = closedForm( B, B, r, L1, k0 / fps );
		const int resumeFrame = static_cast< int >( std::ceil( first.resumeAt * fps ) );
		const int k1          = resumeFrame + 12;
		const double level    = std::min( B, statedRestart( B ) + ( r - 1.0 ) * 12.0 / fps );
		const Closed second   = closedForm( level, B, r, L2, k1 / fps );
		int secondMute        = -1;
		for( int k = 1; k <= k1 + 200; ++k )
		{
			if( k == k1 )
				s.knockSeconds = L2;
			buffer.Step( 1.0 / fps, k == k0 || k == k1, s );
			if( k > k1 && buffer.Muted() && secondMute < 0 )
				secondMute = k;
		}
		const bool ok = second.breaks && secondMute >= 0 && std::fabs( secondMute - second.muteAt * fps ) <= 1.0;
		failures += report( ok, quiet, "skipmodel: a second knock on a part-filled buffer (%.3f s) breaks at frame %d (closed form %.2f)", level,
		                    secondMute, second.muteAt * fps );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --prime: through the plugin's own frame path with no GL. A loud spectrum
// from the first frame must not knock; a real rise later must.
//---------------------------------------------------------------------------
int runPrime( int perturb = 0, bool quiet = false )
{
	int failures = 0;
	for( double origin : { 0.0, 40.0 } )
	{
		Atrac plugin;
		plugin.SetPerturbForTest( perturb );
		//The control is "Sensitivity" (16 characters is the limit, and the
		//spec's "Knock Sensitivity" is 17). This set used to name the old
		//one, fail on stderr and leave the detector at its default 0.5, so
		//the hair trigger this check is about was never the one measured.
		const bool named = set( plugin, "Sensitivity", 1.0f ) && set( plugin, "Buffer", 0.0f );//so a knock is a break, visible at once
		if( !named )
		{
			failures += report( false, quiet, "prime: a control this check sets is not there" );
			continue;
		}
		writeFlatSpectrum( plugin, 0.8f );
		const bool firstKnock = plugin.StepDiscForTest( origin );
		bool steadyKnock      = false;
		for( int k = 1; k <= 12; ++k )
			steadyKnock |= plugin.StepDiscForTest( origin + k / 60.0 );
		//Silence, then a rise: the detector is alive.
		writeFlatSpectrum( plugin, 0.0f );
		for( int k = 13; k <= 60; ++k )
			plugin.StepDiscForTest( origin + k / 60.0 );
		writeFlatSpectrum( plugin, 0.8f );
		const bool laterKnock = plugin.StepDiscForTest( origin + 61 / 60.0 );
		failures += report( !firstKnock && !steadyKnock && laterKnock, quiet,
		                    "prime: first SetTime %.0f s: frame one %s, steady loud %s, a rise after silence %s", origin,
		                    firstKnock ? "KNOCKED" : "quiet", steadyKnock ? "KNOCKED" : "quiet", laterKnock ? "knocks" : "DEAF" );
	}
	return failures;
}

//---------------------------------------------------------------------------
// Rendered checks.
//---------------------------------------------------------------------------
constexpr double kU = 1.0 / 16777216.0;

/// The l2 bound on the reconstruction at unlimited bits. Every stage of the
/// transform is orthogonal, so the l2 norm of an error made at any stage
/// arrives at the output unchanged; each stage's rounding is a dot product
/// of 2M terms (plus the float rounding of the basis, the ramp and their
/// product: three more units), bounded per output by Cauchy-Schwarz and
/// summed over outputs with the overlap counted twice. The colour matrices
/// add their own three-term products, and the inverse matrix's Frobenius
/// norm bounds how it scales what it is handed. See AGENTS.md.
double tdacBound( int N, int Bx, int By, int W, int H )
{
	const double P      = static_cast< double >( Bx ) * N * By * N;//the padded plane
	const double xNorm  = 0.5 * std::sqrt( 3.0 * P );                //|Y-1/2|, |Cb|, |Cr| <= 1/2
	const double kappa  = ( 2.0 * N + 4.0 ) * kU * 1.01;
	const double stages = 4.0 * std::sqrt( 2.0 ) * kappa * xNorm * 1.01;
	const double gamma3 = 3.0 * kU * 1.01;
	const double inErr  = gamma3 * std::sqrt( 3.0 * P );
	const double inv[ 9 ] = { 1.0, 0.0, 1.402, 1.0, -0.344136, -0.714136, 1.0, 1.772, 0.0 };
	double frob           = 0.0;
	for( double a : inv )
		frob += a * a;
	frob                 = std::sqrt( frob );
	const double outErr  = 2.0 * gamma3 * std::sqrt( 3.0 * W * H );
	const double mixErr  = kU * std::sqrt( 3.0 * W * H );
	return frob * ( stages + inErr ) + outErr + mixErr;
}

int runTdac( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures = 0;
	const char* const modeNames[] = { "Long", "Short", "Adaptive" };
	for( int option = 0; option < 3; ++option )
		for( int mode = 0; mode < 3; ++mode )
		{
			const int N  = blockSizeOfOption( option );
			const int Bx = ( W + N - 1 ) / N, By = ( H + N - 1 ) / N;
			Session s;
			Knobs k;
			k.blockSize = option;
			k.blockMode = mode;
			k.mix       = 1.0f;
			prepare( s, k, perturb | codec::kPerturbNoQuantise );
			if( !s.begin( W, H ) )
				return report( false, quiet, "tdac: no session" );
			const std::vector< float > in = texturedCard( W, H, 5u );
			s.render( 0, in );
			const std::vector< float > out = s.readBackFloat();
			double sum = 0.0, worst = 0.0;
			for( size_t i = 0; i < in.size(); i += 4 )
				for( int c = 0; c < 3; ++c )
				{
					const double e = static_cast< double >( out[ i + c ] ) - in[ i + c ];
					sum += e * e;
					worst = std::max( worst, std::fabs( e ) );
				}
			const double l2    = std::sqrt( sum );
			const double bound = tdacBound( N, Bx, By, W, H );
			bool mixed         = true;
			if( mode == codec::kAdaptive )
			{
				const Cells cells = readCells( s );
				int shortCount    = 0;
				for( int by = 0; by < cells.By; ++by )
					for( int bx = 0; bx < cells.Bx; ++bx )
						shortCount += cells.isShort( bx, by ) ? 1 : 0;
				mixed = shortCount > 0 && shortCount < cells.Bx * cells.By;
			}
			s.end();
			failures += report( l2 <= bound && mixed, quiet, "tdac: N=%2d %-8s l2 error %.2e against a bound of %.2e (%.3f of it), worst pixel %.1e%s", N,
			                    modeNames[ mode ], l2, bound, l2 / bound, worst, mixed ? "" : " -- adaptive picked no mixture" );
		}
	return failures;
}

//---------------------------------------------------------------------------
// The masking model and the greedy, stated in double, from a cell's
// coefficients. --budget compares the shader's accounting with this;
// --masking synthesises a picture the statement predicts.
//---------------------------------------------------------------------------
struct CellModel
{
	int nb = 0;
	std::vector< double > peak, energy, threshold;
	std::vector< int > count;
	std::vector< bool > eligible;
};

CellModel statedCellModel( const std::vector< float >& coef, int cw, int N, int bx, int by, bool sh, int ch, double maskingOffsetDb )
{
	CellModel m;
	const int M = sh ? N / 4 : N;
	m.nb        = statedBfuCount( M );
	m.peak.assign( m.nb, 0.0 );
	m.energy.assign( m.nb, 0.0 );
	m.count.assign( m.nb, 0 );
	for( int j = 0; j < m.nb; ++j )
		m.count[ j ] = ( sh ? 16 : 1 ) * statedBfuCoefficients( M, j );
	for( int j = 0; j < N; ++j )
		for( int i = 0; i < N; ++i )
		{
			const int d    = ( i % M ) + ( j % M );
			const int b    = statedBfuOf( M, d );
			const double c = coef[ ( static_cast< size_t >( by * N + j ) * cw + ( bx * N + i ) ) * 4 + ch ];
			m.peak[ b ]    = std::max( m.peak[ b ], std::fabs( c ) );
			m.energy[ b ] += c * c;
		}
	std::vector< double > E( m.nb );
	for( int j = 0; j < m.nb; ++j )
		E[ j ] = m.energy[ j ] / m.count[ j ];
	m.threshold.assign( m.nb, 0.0 );
	m.eligible.assign( m.nb, false );
	const double floorE = ( 0.5 / 255.0 ) * ( 0.5 / 255.0 );
	const double offset = std::pow( 10.0, -maskingOffsetDb / 10.0 );
	for( int j = 0; j < m.nb; ++j )
	{
		double spread = 0.0;
		for( int i = 0; i < m.nb; ++i )
		{
			if( i == j )
				continue;
			const double slope = i < j ? 10.0 : 24.0;
			spread             = std::max( spread, E[ i ] * std::pow( 10.0, -slope * std::abs( i - j ) / 10.0 ) );
		}
		m.threshold[ j ] = std::max( floorE, spread * offset );
		//In the queue at all: above the absolute floor. Its place in the
		//queue: E / T, below one for a masked band.
		m.eligible[ j ] = E[ j ] > floorE;
	}
	return m;
}

/// The stated greedy: the band with the highest E / T (divided by 16 for
/// its first two bits and by 4 for every bit after) takes the next
/// increment that fits; ties to the lowest band; until nothing fits.
std::vector< int > statedGreedy( const CellModel& m, int budget )
{
	std::vector< int > wl( m.nb, 0 );
	std::vector< double > ratio( m.nb, 0.0 );
	for( int j = 0; j < m.nb; ++j )
		ratio[ j ] = m.eligible[ j ] ? ( m.energy[ j ] / m.count[ j ] ) / m.threshold[ j ] : 0.0;
	int left = budget;
	for( ;; )
	{
		int best     = -1;
		double bestR = 0.0;
		for( int j = 0; j < m.nb; ++j )
		{
			if( ratio[ j ] <= 0.0 || wl[ j ] >= 16 )
				continue;
			const int cost = ( wl[ j ] == 0 ? 2 : 1 ) * m.count[ j ];
			if( cost <= left && ratio[ j ] > bestR )
			{
				bestR = ratio[ j ];
				best  = j;
			}
		}
		if( best < 0 )
			break;
		const int step = wl[ best ] == 0 ? 2 : 1;
		left -= step * m.count[ best ];
		wl[ best ] += step;
		ratio[ best ] *= step == 2 ? 1.0 / 16.0 : 0.25;
	}
	return wl;
}

int runBudget( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures = 0;
	for( int option = 0; option < 3; ++option )
		for( double bpp : { 0.2, 0.5, 1.5 } )
		{
			const int N = blockSizeOfOption( option );
			Session s;
			Knobs k;
			k.blockSize = option;
			k.blockMode = codec::kAdaptive;
			k.bitRate   = sliderForBpp( bpp );
			k.masking   = 0.6f;
			k.chromaBits = 0.25f;
			prepare( s, k, perturb );
			if( !s.begin( W, H ) )
				return report( false, quiet, "budget: no session" );
			s.render( 0, texturedCard( W, H, 9u ) );
			int cw = 0, chh = 0;
			const std::vector< float > coef = s.coefficients( cw, chh );
			const Allocation alloc          = readAllocation( s );
			const Cells cells               = readCells( s );
			s.end();

			const double statedBppValue = statedBpp( k.bitRate );
			const int budgetLuma        = static_cast< int >( std::floor( statedBppValue * N * N ) );
			const int budgetChroma      = static_cast< int >( std::floor( statedBppValue * N * N * 0.25 ) );
			const double offsetDb       = statedMaskingOffsetDb( 0.6 );

			int cellsChecked = 0, overspent = 0, wasteful = 0, floorGotBits = 0, badWord = 0, badSf = 0, sfChecked = 0, sameAsStated = 0;
			double worstSpend = 0.0, worstWaste = 0.0;
			for( int by = 0; by < cells.By; ++by )
				for( int bx = 0; bx < cells.Bx; ++bx )
				{
					const bool sh = cells.isShort( bx, by );
					for( int ch = 0; ch < 3; ++ch )
					{
						const CellModel m = statedCellModel( coef, cw, N, bx, by, sh, ch, offsetDb );
						const int budget  = ch == 0 ? budgetLuma : budgetChroma;
						const std::vector< int > stated = statedGreedy( m, budget );
						int cost          = 0;
						int minIncrement  = -1;
						bool same         = true;
						const double floorE = ( 0.5 / 255.0 ) * ( 0.5 / 255.0 );
						for( int j = 0; j < m.nb; ++j )
						{
							const auto [ wl, sf ] = alloc.of( bx, by, ch, j );
							if( wl == 1 || wl > 16 )
								++badWord;
							cost += wl * m.count[ j ];
							same &= wl == stated[ j ];
							//A band clearly below the absolute floor must be zero. Clearly: a
							//tenth of a dB clear of it, so a float/double disagreement at the
							//boundary is not read as a silent band being coded.
							const double margin = m.energy[ j ] / m.count[ j ] / floorE;
							if( margin < std::pow( 10.0, -0.01 ) && wl > 0 )
								++floorGotBits;
							if( margin > std::pow( 10.0, 0.01 ) && wl < 16 )
							{
								const int inc = ( wl == 0 ? 2 : 1 ) * m.count[ j ];
								minIncrement  = minIncrement < 0 ? inc : std::min( minIncrement, inc );
							}
							//The scale factor: the smallest entry not below the peak, unless
							//the peak sits within a float of an entry.
							int stated = 63;
							for( int i = 0; i < 64; ++i )
								if( statedScaleFactor( i ) >= m.peak[ j ] )
								{
									stated = i;
									break;
								}
							const bool nearEdge = std::fabs( statedScaleFactor( stated ) / std::max( m.peak[ j ], 1e-30 ) - 1.0 ) < 1e-5
							                      || ( stated > 0 && std::fabs( statedScaleFactor( stated - 1 ) / std::max( m.peak[ j ], 1e-30 ) - 1.0 ) < 1e-5 );
							if( m.peak[ j ] > 0.0 && !nearEdge )
							{
								++sfChecked;
								if( sf != stated )
									++badSf;
							}
						}
						++cellsChecked;
						sameAsStated += same ? 1 : 0;
						worstSpend = std::max( worstSpend, static_cast< double >( cost ) / std::max( budget, 1 ) );
						if( cost > budget )
							++overspent;
						if( minIncrement > 0 )
						{
							worstWaste = std::max( worstWaste, static_cast< double >( budget - cost ) / minIncrement );
							if( budget - cost >= minIncrement )
								++wasteful;
						}
					}
				}
			//The pass/fail is the accounting, read from the shader's own allocation.
			//The stated greedy's agreement is reported, not asserted: two near-equal
			//ratios can order differently in float and in double, and a swap between
			//them is a different allocation of the same budget, not a wrong one.
			const bool ok = overspent == 0 && wasteful == 0 && floorGotBits == 0 && badWord == 0 && badSf == 0;
			failures += report( ok, quiet,
			                    "budget: N=%2d %.1f bpp (%d/%d bits): %d cell-channels, %d over budget (worst %.3f of it), %d wasted an increment (worst %.2f of one), %d silent bands coded, %d bad word lengths, %d/%d scale factors off; %d identical to the stated greedy",
			                    N, bpp, budgetLuma, budgetChroma, cellsChecked, overspent, worstSpend, wasteful, worstWaste, floorGotBits, badWord, badSf, sfChecked, sameAsStated );
		}
	return failures;
}

//---------------------------------------------------------------------------
// --preecho: how far before a step its quantisation noise reaches. The
// picture is mid grey up to the edge and bright from it. Mid grey is Y = 0
// exactly, so every block whose support holds only grey has every
// coefficient at zero and decodes to grey exactly: left of the edge the
// only error there can be is noise from a block that saw the step. That is
// pre-echo, and its extent is a property of the window: a long block whose
// support holds the edge reaches N before it; a short block 3N/8. The
// right of the edge is not measured -- a bright flat field is not a single
// coefficient of an MLT and its own ripple would drown the measurement.
//---------------------------------------------------------------------------
int preechoExtent( const std::vector< float >& in, const std::vector< float >& out, int W, int H, int edge )
{
	//One 8-bit code: the smallest difference a display could show.
	const double tau = 1.0 / 255.0;
	int extent       = 0;
	for( int y = 0; y < H; ++y )
		for( int x = 0; x < edge; ++x )
		{
			const size_t i = ( static_cast< size_t >( y ) * W + x ) * 4;
			if( std::fabs( static_cast< double >( out[ i ] ) - in[ i ] ) > tau )
				extent = std::max( extent, edge - x );
		}
	return extent;
}

int runPreecho( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures = 0;
	for( int option = 0; option < 3; ++option )
	{
		const int N      = blockSizeOfOption( option );
		const int Bx     = ( W + N - 1 ) / N;
		const int bxEdge = Bx / 2;
		const int edge   = bxEdge * N + N / 2;
		const std::vector< float > in = stepCard( W, H, edge, 0.5, 0.85 );
		int ext[ 3 ] = { 0, 0, 0 };
		bool adaptiveShortAtEdge = false, adaptiveLongBeside = false;
		for( int mode = 0; mode < 3; ++mode )
		{
			Session s;
			Knobs k;
			k.blockSize = option;
			k.blockMode = mode;
			k.bitRate   = sliderForBpp( 0.15 );
			prepare( s, k, perturb );
			if( !s.begin( W, H ) )
				return report( false, quiet, "preecho: no session" );
			s.render( 0, in );
			ext[ mode ] = preechoExtent( in, s.readBackFloat(), W, H, edge );
			if( mode == codec::kAdaptive )
			{
				const Cells cells   = readCells( s );
				adaptiveShortAtEdge = true;
				adaptiveLongBeside  = true;
				for( int by = 0; by < cells.By; ++by )
				{
					adaptiveShortAtEdge &= cells.isShort( bxEdge, by );
					adaptiveLongBeside &= !cells.isShort( bxEdge - 1, by ) && !cells.isShort( bxEdge + 1, by );
				}
			}
			s.end();
		}
		const int longBound  = N;
		const int shortBound = 3 * N / 8;
		const bool ok = ext[ 0 ] <= longBound && ext[ 1 ] <= shortBound && ext[ 2 ] <= shortBound && ext[ 0 ] > ext[ 1 ]
		                && adaptiveShortAtEdge && adaptiveLongBeside;
		failures += report( ok, quiet,
		                    "preecho: N=%2d reaches %d px before the edge in Long (bound %d), %d in Short (bound %d), %d in Adaptive (bound %d); adaptive cells at the edge %s, beside it %s",
		                    N, ext[ 0 ], longBound, ext[ 1 ], shortBound, ext[ 2 ], shortBound, adaptiveShortAtEdge ? "short" : "NOT SHORT",
		                    adaptiveLongBeside ? "long" : "NOT LONG" );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --snr
//---------------------------------------------------------------------------
int runSnr( int W, int H, int perturb = 0, bool quiet = false )
{
	const std::vector< float > in = rateCard( W, H );
	double signal                 = 0.0;
	for( size_t i = 0; i < in.size(); i += 4 )
		for( int c = 0; c < 3; ++c )
			signal += static_cast< double >( in[ i + c ] ) * in[ i + c ];
	std::vector< double > snr;
	std::string detail;
	for( double bpp : { 0.1, 0.2, 0.4, 0.8, 1.6, 3.2 } )
	{
		Session s;
		Knobs k;
		k.bitRate = sliderForBpp( bpp );
		prepare( s, k, perturb );
		if( !s.begin( W, H ) )
			return report( false, quiet, "snr: no session" );
		s.render( 0, in );
		const std::vector< float > out = s.readBackFloat();
		s.end();
		double noise = 0.0;
		for( size_t i = 0; i < in.size(); i += 4 )
			for( int c = 0; c < 3; ++c )
			{
				const double e = static_cast< double >( out[ i + c ] ) - in[ i + c ];
				noise += e * e;
			}
		snr.push_back( 10.0 * std::log10( signal / std::max( noise, 1e-30 ) ) );
		char buf[ 48 ];
		std::snprintf( buf, sizeof buf, " %.1f bpp: %.2f dB", bpp, snr.back() );
		detail += buf;
	}
	//Strictly rising: the claim is monotonic, and the same allocation gives
	//the same picture to the bit, so "equal" is a real failure (the Bit Rate
	//ignored negative) and not noise.
	bool rising      = true;
	double worstStep = 1e9;
	for( size_t i = 1; i < snr.size(); ++i )
	{
		worstStep = std::min( worstStep, snr[ i ] - snr[ i - 1 ] );
		rising &= snr[ i ] > snr[ i - 1 ];
	}
	return report( rising, quiet, "snr: %s -- strictly rising, smallest step per doubling %.2f dB", detail.c_str(), worstStep );
}

//---------------------------------------------------------------------------
// --masking: a picture made of two basis functions of one long block, so
// the cell's coefficients are known exactly: a strong one in BFU 3 and a
// weak one 24 dB down in BFU 4, the band beside it. On a budget of 48 bits
// (0.19 bpp x 256): with Masking on the weak band's place in the queue is
// E/T = -18 dB, the strong band is driven down to it at 10 bits (40 of the
// 48), and the weak band's first increment (2 bits x 11 coefficients = 22)
// no longer fits, so it is zeroed. With Masking off the weak band's E/T is
// +9 dB, the strong band reaches that at 5 bits (20), and the weak band's
// 22 fit. Both from the statement above, before the shader was asked.
//---------------------------------------------------------------------------
int runMasking( int W, int H, int perturb = 0, bool quiet = false )
{
	const int N  = 16;
	const int Bx = ( W + N - 1 ) / N, By = ( H + N - 1 ) / N;
	if( Bx < 3 || By < 3 )
		return report( false, quiet, "masking: the raster is too small for an interior cell" );
	const int bx = Bx / 2, by = By / 2;
	const double A = 0.3, B = A * std::pow( 10.0, -24.0 / 20.0 );

	//The picture, in GL orientation: grey, plus the two functions in cell
	//(bx, by), whose window is the plain sine window (interior, long).
	std::vector< float > pic( static_cast< size_t >( W ) * H * 4 );
	auto p1 = []( int pos, int s, int k, int M ) {
		const int n = pos - ( s - M / 2 );
		if( n < 0 || n >= 2 * M )
			return 0.0;
		return statedSineWindow( n, M ) * statedBasis( n, k, M );
	};
	for( int y = 0; y < H; ++y )
		for( int x = 0; x < W; ++x )
		{
			const double v = 0.5 + p1( y, by * N, 0, N ) * ( A * p1( x, bx * N, 3, N ) + B * p1( x, bx * N, 4, N ) );
			float* px      = pic.data() + ( static_cast< size_t >( y ) * W + x ) * 4;
			px[ 0 ] = px[ 1 ] = px[ 2 ] = static_cast< float >( v );
			px[ 3 ] = 1.0f;
		}

	int failures = 0;
	for( float masking : { 1.0f, 0.0f } )
	{
		Session s;
		Knobs k;
		k.blockSize = 1;
		k.blockMode = codec::kLong;
		k.bitRate   = sliderForBpp( 0.19 );
		k.masking   = masking;
		prepare( s, k, perturb );
		if( !s.begin( W, H ) )
			return report( false, quiet, "masking: no session" );
		s.renderGL( 0, pic );
		int cw = 0, chh = 0;
		const std::vector< float > coef = s.coefficients( cw, chh );
		const Allocation alloc          = readAllocation( s );
		s.end();
		const double c3 = coef[ ( static_cast< size_t >( by * N ) * cw + bx * N + 3 ) * 4 ];
		const double c4 = coef[ ( static_cast< size_t >( by * N ) * cw + bx * N + 4 ) * 4 ];
		const auto [ wl3, sf3 ] = alloc.of( bx, by, 0, 3 );
		const auto [ wl4, sf4 ] = alloc.of( bx, by, 0, 4 );
		const bool coefficientsAsPlanted = std::fabs( c3 - A ) < 1e-4 && std::fabs( c4 - B ) < 1e-4;
		const int budget = static_cast< int >( std::floor( statedBpp( k.bitRate ) * N * N ) );
		const bool ok = coefficientsAsPlanted && budget == 48 && wl3 > 0 && ( masking > 0.5f ? wl4 == 0 : wl4 > 0 );
		failures += report( ok, quiet, "masking: Masking %s, %d bits: coefficient (3,0) = %.4f (planted %.4f), (4,0) = %.5f (planted %.5f); BFU 3 gets %d bits, BFU 4 gets %d (%s)",
		                    masking > 0.5f ? "on " : "off", budget, c3, A, c4, B, wl3, wl4, masking > 0.5f ? "must be 0" : "must be > 0" );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --skip: read out of the picture. A held frame is one that did not change
// while the input did; the moving card changes every frame.
//---------------------------------------------------------------------------
struct HeldRun
{
	int first = -1, last = -1, runs = 0;
};

HeldRun heldFrames( const std::vector< bool >& held )
{
	HeldRun r;
	for( size_t k = 0; k < held.size(); ++k )
	{
		if( held[ k ] && ( k == 0 || !held[ k - 1 ] ) )
			++r.runs;
		if( held[ k ] )
		{
			if( r.first < 0 )
				r.first = static_cast< int >( k );
			r.last = static_cast< int >( k );
		}
	}
	return r;
}

/// Held if the output moved by less than a few float ulps between frames
/// (the mix at 1.0 may not return the held texel bit-exactly); playing if
/// the moving bar moved it by a lot.
bool isHeld( const std::vector< float >& a, const std::vector< float >& b )
{
	double worst = 0.0;
	for( size_t i = 0; i < a.size(); ++i )
		worst = std::max( worst, std::fabs( static_cast< double >( a[ i ] ) - b[ i ] ) );
	return worst < 1e-5;
}

int runSkip( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures = 0;
	struct Case
	{
		double B, r, L;
	};
	const int k0       = 12;
	const Case cases[] = { { 0.5, 2.0, 1.0 }, { 0.5, 2.0, 0.25 }, { 0.5, 4.0, 1.0 } };
	for( const Case& c : cases )
	{
		Session s;
		Knobs k;
		k.buffer      = sliderForBuffer( c.B );
		k.readSpeed   = sliderForReadSpeed( c.r );
		k.knockLength = sliderForKnock( c.L );
		k.sensitivity = 0.0f;
		prepare( s, k, perturb );
		if( !s.begin( W, H ) )
			return report( false, quiet, "skip: no session" );
		const Closed expect = closedForm( c.B, c.B, c.r, c.L, k0 / 60.0 );
		const int frames    = static_cast< int >( expect.resumeAt * 60.0 ) + 20;
		std::vector< bool > held( frames, false );
		std::vector< float > previous;
		for( int f = 0; f < frames; ++f )
		{
			if( f == k0 )
				knock( s.plugin );
			s.render( f, movingCard( W, H, f ) );
			std::vector< float > out = s.readBackFloat();
			if( f > 0 )
				held[ f ] = isHeld( previous, out );
			previous = std::move( out );
		}
		s.end();
		const HeldRun run = heldFrames( held );
		bool ok;
		char detail[ 200 ];
		if( !expect.breaks )
		{
			ok = run.first < 0;
			std::snprintf( detail, sizeof detail, "never breaks: %s", run.first < 0 ? "no frame held" : "HELD" );
		}
		else
		{
			//The first held frame is the one after the break (it repeats the
			//last decoded one); the last held frame is the one before the
			//resume. One frame of slack either way: time arrives a frame at a
			//time.
			const double muteFrame   = expect.muteAt * 60.0 + 1.0;
			const double resumeFrame = expect.resumeAt * 60.0;
			ok = run.runs == 1 && std::fabs( run.first - muteFrame ) <= 1.0 && std::fabs( run.last - ( resumeFrame - 1.0 ) ) <= 1.0;
			std::snprintf( detail, sizeof detail, "held frames %d..%d in %d run(s); closed form: first held %.2f, last held %.2f", run.first, run.last,
			               run.runs, muteFrame, resumeFrame - 1.0 );
		}
		failures += report( ok, quiet, "skip: B=%.2f s r=%.0fx L=%.2f s knock at frame %d: %s", c.B, c.r, c.L, k0, detail );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --resize: a resize in the middle of a mute keeps the held picture (shown
// scaled) and the disc's state.
//---------------------------------------------------------------------------
/// Where the moving bar is, as a fraction of the width: the column whose
/// mean luma is highest. A mean over the whole picture cannot tell the held
/// picture from the live one (the card is the same card with the bar
/// elsewhere); this can.
double barAt( const std::vector< float >& pixels, int w, int h )
{
	int best          = 0;
	double bestColumn = -1.0;
	for( int x = 0; x < w; ++x )
	{
		double column = 0.0;
		for( int y = 0; y < h; ++y )
		{
			const float* px = pixels.data() + ( static_cast< size_t >( y ) * w + x ) * 4;
			column += 0.299 * px[ 0 ] + 0.587 * px[ 1 ] + 0.114 * px[ 2 ];
		}
		if( column > bestColumn )
		{
			bestColumn = column;
			best       = x;
		}
	}
	return ( best + 0.5 ) / w;
}

int runResize( int W, int H, int perturb = 0, bool quiet = false )
{
	const double B = 0.5, r = 2.0, L = 2.0;
	const int k0   = 12;
	Session s;
	Knobs k;
	k.buffer      = sliderForBuffer( B );
	k.readSpeed   = sliderForReadSpeed( r );
	k.knockLength = sliderForKnock( L );
	k.sensitivity = 0.0f;
	prepare( s, k, perturb );
	if( !s.begin( W, H ) )
		return report( false, quiet, "resize: no session" );
	const Closed expect = closedForm( B, B, r, L, k0 / 60.0 );
	const int resizeAt  = static_cast< int >( expect.muteAt * 60.0 ) + 15;
	const int frames    = static_cast< int >( expect.resumeAt * 60.0 ) + 20;
	const int W2 = W + W / 2, H2 = H + H / 2;
	std::vector< bool > held( frames, false );
	std::vector< float > previous;
	double meanBefore = 0.0, meanAfter = 0.0, barBefore = 0.0, barAfter = 0.0;
	bool mutedAtResize = false;
	for( int f = 0; f < frames; ++f )
	{
		if( f == k0 )
			knock( s.plugin );
		if( f == resizeAt )
		{
			//The picture on show just before, for its mean.
			for( size_t i = 0; i < previous.size(); i += 4 )
				meanBefore += 0.299 * previous[ i ] + 0.587 * previous[ i + 1 ] + 0.114 * previous[ i + 2 ];
			meanBefore /= static_cast< double >( W ) * H;
			barBefore     = barAt( previous, W, H );
			mutedAtResize = s.plugin.MutedForTest();
			s.resize( W2, H2 );
		}
		const int w = f < resizeAt ? W : W2, h = f < resizeAt ? H : H2;
		s.render( f, movingCard( w, h, f ) );
		std::vector< float > out = s.readBackFloat();
		if( f == resizeAt )
		{
			for( size_t i = 0; i < out.size(); i += 4 )
				meanAfter += 0.299 * out[ i ] + 0.587 * out[ i + 1 ] + 0.114 * out[ i + 2 ];
			meanAfter /= static_cast< double >( W2 ) * H2;
			barAfter = barAt( out, W2, H2 );
		}
		if( f > 0 && f != resizeAt )
			held[ f ] = isHeld( previous, out );
		previous = std::move( out );
	}
	s.end();
	const HeldRun run = heldFrames( held );
	//The mean of a bilinearly resampled picture differs from the original's
	//by at most the half texel of picture that each edge gains or loses:
	//range x ( 1/W + 1/H ).
	const double meanBound   = 1.0 / W + 1.0 / H;
	//The bar is where the held picture had it, to within the two held
	//columns a resample can move a column mean's peak by.
	const double barBound    = 2.0 / W;
	const double resumeFrame = expect.resumeAt * 60.0;
	const bool ok = mutedAtResize && std::fabs( meanAfter - meanBefore ) <= meanBound && std::fabs( barAfter - barBefore ) <= barBound && run.first > 0
	                && std::fabs( run.last - ( resumeFrame - 1.0 ) ) <= 1.0;
	return report( ok, quiet, "resize: %dx%d -> %dx%d at frame %d while %s; held mean %.4f before, %.4f after (bound %.4f); the bar at %.3f before, %.3f after (bound %.3f); last held frame %d (closed form %.2f)",
	               W, H, W2, H2, resizeAt, mutedAtResize ? "muted" : "NOT MUTED", meanBefore, meanAfter, meanBound, barBefore, barAfter, barBound, run.last, resumeFrame - 1.0 );
}

//---------------------------------------------------------------------------
// --clock: the clock alone, no GL, with a wall time of its own laid out the
// way a host lays its draws out. Resolume hands SetTime milliseconds, from
// an origin measured at 88,113,550 ms on this Mac a minute after a launch,
// and draws each instant two or more times (preview, output, thumbnails)
// with the same time. Four statements:
//
//   - the unit is decided, as milliseconds, within eight instants, whether
//     the repeats come right behind the first draw or late in the frame;
//   - every draw of an instant reads the same time, from the first instant
//     (before the unit is decided as well as after);
//   - from the instant the unit is decided, every instant steps by the
//     host's own delta, that one included -- at 50 Hz, where a nominal
//     frame is not the host's, and for a host in seconds whose clock sits
//     a quarter of a second from the wall clock, where the old switch
//     believed a step across the two;
//   - a host clock that stops: eight repeats, then every call counts again
//     (and reads the same, stopped, time) until it moves.
//---------------------------------------------------------------------------
struct ClockRun
{
	int decidedAt      = -1;
	double scale       = 0.0;
	double worstSpread = 0.0;///< the largest difference in Now() between draws of one instant
	double worstStep   = 0.0;///< the largest |step - host step| from the instant the unit was decided
	double switchStep  = -1.0;///< the step on that instant
};

/// `instants` instants of `hostStep` in the host's unit (`unit` seconds
/// each), one real `frame` apart in wall time, drawn at the wall offsets
/// `draws` within each.
ClockRun driveClock( double origin, double hostStep, double unit, double wall0, const std::vector< double >& draws, int instants )
{
	atrac::Clock clock;
	ClockRun r;
	const double frame = hostStep * unit;
	double previous    = 0.0;
	for( int k = 0; k < instants; ++k )
	{
		double first = 0.0;
		for( size_t d = 0; d < draws.size(); ++d )
		{
			clock.SetWallForTest( wall0 + k * frame + draws[ d ] );
			clock.Update( origin + k * hostStep );
			if( d == 0 )
				first = clock.Now();
			else
				r.worstSpread = std::max( r.worstSpread, std::fabs( clock.Now() - first ) );
		}
		if( k > 0 && r.decidedAt < 0 && clock.ClockScale() != 0.0 )
		{
			r.decidedAt  = k;
			r.scale      = clock.ClockScale();
			r.switchStep = first - previous;
			r.worstStep  = std::fabs( r.switchStep - frame );
		}
		else if( r.decidedAt >= 0 )
			r.worstStep = std::max( r.worstStep, std::fabs( ( first - previous ) - frame ) );
		previous = first;
	}
	return r;
}

int runClock( bool quiet = false )
{
	int failures             = 0;
	const double kResolume   = 88113550.0;//ms
	const double kStepTol    = 1e-9;
	struct Case
	{
		const char* what;
		double origin, hostStep, unit, wall0;
		std::vector< double > draws;
		double wantScale;
	};
	const Case cases[] = {
		{ "Resolume, 60 Hz, three draws, the repeats late in the frame", kResolume, 1000.0 / 60.0, 0.001, 3.0, { 0.0, 0.0158, 0.0161 }, 0.001 },
		{ "Resolume, 60 Hz, three draws, the repeats right behind", kResolume, 1000.0 / 60.0, 0.001, 3.0, { 0.0, 0.0003, 0.0006 }, 0.001 },
		{ "Resolume, 50 Hz, one draw", kResolume, 20.0, 0.001, 3.0, { 0.0 }, 0.001 },
		{ "a host in seconds, a quarter second from the wall clock", 3.25, 1.0 / 60.0, 1.0, 3.0, { 0.0 }, 1.0 },
		{ "a host in seconds, two draws", 40.0, 1.0 / 60.0, 1.0, 3.0, { 0.0, 0.012 }, 1.0 },
	};
	for( const Case& c : cases )
	{
		const ClockRun r = driveClock( c.origin, c.hostStep, c.unit, c.wall0, c.draws, 120 );
		const bool ok    = r.decidedAt > 0 && r.decidedAt <= 8 && r.scale == c.wantScale && r.worstSpread == 0.0 && r.worstStep < kStepTol;
		if( r.decidedAt < 0 )
			failures += report( false, quiet, "clock: %s: the unit was NEVER decided in 120 instants; draws of one instant %.2f ms apart", c.what,
			                    r.worstSpread * 1000.0 );
		else
			failures += report( ok, quiet, "clock: %s: %s at instant %d; draws of one instant %.2f ms apart; the switch stepped %.3f ms (the host %.3f), worst step %.1e s off",
			                    c.what, r.scale == 0.001 ? "milliseconds" : "seconds", r.decidedAt, r.worstSpread * 1000.0, r.switchStep * 1000.0,
			                    c.hostStep * c.unit * 1000.0, r.worstStep );
	}

	//A host clock that stops while the host goes on drawing: decided first,
	//then forty draws a frame apart at one host time, then the clock moves.
	{
		atrac::Clock clock;
		const double step = 1000.0 / 60.0;
		int k             = 0;
		for( ; k < 30; ++k )
		{
			clock.SetWallForTest( 3.0 + k / 60.0 );
			clock.Update( kResolume + k * step );
		}
		const double stoppedAt = clock.Now();
		int repeats = 0, firstCounted = -1, repeatsAfter = 0;
		bool still = true;
		for( int d = 0; d < 40; ++d, ++k )
		{
			clock.SetWallForTest( 3.0 + k / 60.0 );
			clock.Update( kResolume + 29 * step );
			if( clock.Repeated() )
			{
				++repeats;
				if( firstCounted >= 0 )
					++repeatsAfter;
			}
			else if( firstCounted < 0 )
				firstCounted = d;
			still = still && clock.Now() == stoppedAt;
		}
		clock.SetWallForTest( 3.0 + k / 60.0 );
		clock.Update( kResolume + 30 * step );
		const double moved = clock.Now() - stoppedAt;
		clock.Update( kResolume + 30 * step );
		const bool repeatAgain = clock.Repeated();
		const bool ok = clock.ClockScale() == 0.001 && repeats == atrac::Clock::kMaxRepeats && firstCounted == atrac::Clock::kMaxRepeats && repeatsAfter == 0
		                && still && std::fabs( moved - step * 0.001 ) < kStepTol && repeatAgain;
		failures += report( ok, quiet, "clock: a host clock that stops: %d repeats, then every call counts (from draw %d, %d repeats after), the time %s; moving again steps %.3f ms, and a repeat is one again: %s",
		                    repeats, firstCounted + 1, repeatsAfter, still ? "held" : "MOVED", moved * 1000.0, repeatAgain ? "yes" : "no" );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --alpha: a keyed clip, handed over as an effect is handed one in
// Resolume -- premultiplied (measured, 7.29 and 7.27.1). A textured disc
// with a soft edge and a half-transparent panel, on (0, 0, 0, 0). What was
// coded is the premultiplied colour, the clip over black, and the coder's
// ringing and a starved cell's grey reach into the transparent part; the
// host composites colour at alpha 0 as light ADDED to the layer below.
//
//   - no pixel the clip leaves transparent comes back with any colour, at
//     the default rate, starved at 0.1 bpp, at Mix 0.5, and under Show
//     Blocks and Show Bits;
//   - every part-transparent pixel comes back a premultiplied colour,
//     0 <= rgb <= alpha;
//   - the alpha comes back as it went in;
//   - through a hold, the picture held is the held frame's in all four
//     channels -- not its colour under the live clip's alpha -- and nothing
//     is lit where the held frame is transparent.
//---------------------------------------------------------------------------
std::vector< float > keyedCard( int W, int H, double centre )
{
	std::vector< float > p( static_cast< size_t >( W ) * H * 4, 0.0f );
	const std::vector< float > tex = texturedCard( W, H, 9u );
	const double R                 = 0.3 * H;
	const double feather           = std::max( 2.0, H / 30.0 );
	for( int y = 0; y < H; ++y )
		for( int x = 0; x < W; ++x )
		{
			const size_t i  = ( static_cast< size_t >( y ) * W + x ) * 4;
			const double dx = x + 0.5 - centre * W, dy = y + 0.5 - 0.5 * H;
			double a        = std::clamp( ( R - std::sqrt( dx * dx + dy * dy ) ) / feather, 0.0, 1.0 );
			double r = tex[ i ], g = tex[ i + 1 ], b = tex[ i + 2 ];
			if( x >= 0.72 * W && x < 0.92 * W && y >= 0.2 * H && y < 0.8 * H )
			{
				a = 0.5;
				r = 0.85;
				g = 0.45 + 0.3 * hash01( 31u, static_cast< uint32_t >( x / 2 ), static_cast< uint32_t >( y / 2 ) );
				b = 0.25;
			}
			p[ i ]     = static_cast< float >( r * a );
			p[ i + 1 ] = static_cast< float >( g * a );
			p[ i + 2 ] = static_cast< float >( b * a );
			p[ i + 3 ] = static_cast< float >( a );
		}
	return p;
}

struct AlphaStats
{
	int transparent = 0, lit = 0, partial = 0, outside = 0;
	double worstLit = 0.0, worstOutside = 0.0, worstAlpha = 0.0;
};

AlphaStats alphaStats( const std::vector< float >& in, const std::vector< float >& out )
{
	AlphaStats s;
	for( size_t i = 0; i < in.size(); i += 4 )
	{
		const float a = in[ i + 3 ];
		s.worstAlpha  = std::max( s.worstAlpha, std::fabs( static_cast< double >( out[ i + 3 ] ) - a ) );
		if( a == 0.0f )
		{
			++s.transparent;
			const double m = std::max( { out[ i ], out[ i + 1 ], out[ i + 2 ] } );
			if( m > 0.0 )
			{
				++s.lit;
				s.worstLit = std::max( s.worstLit, m );
			}
		}
		else if( a < 1.0f )
		{
			++s.partial;
			for( int c = 0; c < 3; ++c )
			{
				const double over = std::max( -static_cast< double >( out[ i + c ] ), static_cast< double >( out[ i + c ] ) - out[ i + 3 ] );
				if( over > 1e-6 )
				{
					++s.outside;
					s.worstOutside = std::max( s.worstOutside, over );
					break;
				}
			}
		}
	}
	return s;
}

int runAlpha( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures = 0;
	struct Look
	{
		const char* what;
		float bpp;
		float mix;
		bool views;
	};
	const Look looks[] = {
		{ "defaults (0.5 bpp)", 0.5f, 1.0f, false },
		{ "starved (0.1 bpp)", 0.1f, 1.0f, false },
		{ "Mix 0.5", 0.5f, 0.5f, false },
		{ "Show Blocks and Show Bits", 0.5f, 1.0f, true },
	};
	const std::vector< float > in = keyedCard( W, H, 0.42 );
	for( const Look& look : looks )
	{
		Session s;
		Knobs k;
		k.bitRate    = sliderForBpp( look.bpp );
		k.mix        = look.mix;
		k.showBlocks = look.views;
		k.showBits   = look.views;
		prepare( s, k, perturb );
		if( !s.begin( W, H ) )
			return report( false, quiet, "alpha: no session" );
		s.render( 0, in );
		const std::vector< float > out = s.readBackFloat();
		s.end();
		const AlphaStats a = alphaStats( in, out );
		const bool ok      = a.transparent > 0 && a.partial > 0 && a.lit == 0 && a.outside == 0 && a.worstAlpha <= 1e-6;
		failures += report( ok, quiet, "alpha: %s: %d of %d transparent pixels lit (brightest %.3f), %d of %d part-transparent outside 0..alpha (worst %.3f), alpha off by %.1e",
		                    look.what, a.lit, a.transparent, a.worstLit, a.outside, a.partial, a.worstOutside, a.worstAlpha );
	}

	//A hold, with the subject moving under it.
	{
		Session s;
		Knobs k;
		k.buffer      = 0.0f;
		k.knockLength = sliderForKnock( 1.0 );
		k.sensitivity = 0.0f;
		prepare( s, k, perturb );
		if( !s.begin( W, H ) )
			return report( false, quiet, "alpha: no session" );
		const int k0 = 4, last = 30;
		std::vector< float > first;
		bool allHeld = true, muted = true;
		int lit      = 0;
		for( int f = 0; f <= last; ++f )
		{
			if( f == k0 )
				knock( s.plugin );
			s.render( f, keyedCard( W, H, 0.30 + 0.006 * f ) );
			std::vector< float > out = s.readBackFloat();
			if( f >= k0 )
				muted = muted && s.plugin.MutedForTest();
			if( f == k0 )
				first = out;
			else if( f > k0 )
				allHeld = allHeld && isHeld( first, out );
			if( f == last )
				for( size_t i = 0; i < out.size(); i += 4 )
					if( out[ i + 3 ] == 0.0f && std::max( { out[ i ], out[ i + 1 ], out[ i + 2 ] } ) > 0.0f )
						++lit;
		}
		s.end();
		const bool ok = muted && allHeld && lit == 0;
		failures += report( ok, quiet, "alpha: a hold from frame %d to %d with the subject moving: %s in all four channels; %d pixels lit at alpha 0 at frame %d", k0, last,
		                    !muted ? "NOT MUTED" : allHeld ? "the held frame, held" : "the picture MOVED", lit, last );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --views: Show Blocks and Show Bits describe the held picture's coding, so
// through a hold they hold with it -- they used to follow the live clip's
// cells over the frozen allocation -- and still hold when Block Size
// changes in the middle of it. Each view is checked to draw something.
//---------------------------------------------------------------------------
int runViews( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures = 0;
	for( int view = 0; view < 2; ++view )
	{
		const char* name = view == 0 ? "Show Bits" : "Show Blocks";
		std::vector< float > lastOut, plainOut;
		bool allHeld = true, muted = true;
		int firstMoved = -1;
		const int k0 = 3, change = 20, last = 40;
		for( int pass = 0; pass < 2; ++pass )
		{
			Session s;
			Knobs k;
			k.buffer      = 0.0f;
			k.knockLength = 1.0f;//5 s
			k.sensitivity = 0.0f;
			k.showBits    = pass == 0 && view == 0;
			k.showBlocks  = pass == 0 && view == 1;
			prepare( s, k, perturb );
			if( !s.begin( W, H ) )
				return report( false, quiet, "views: no session" );
			std::vector< float > previous;
			for( int f = 0; f <= last; ++f )
			{
				if( f == k0 )
					knock( s.plugin );
				if( f == change )
					set( s.plugin, "Block Size", 0.0f );
				s.render( f, movingCard( W, H, f ) );
				std::vector< float > out = s.readBackFloat();
				if( pass == 0 && f > k0 )
				{
					muted = muted && s.plugin.MutedForTest();
					if( !isHeld( previous, out ) )
					{
						allHeld = false;
						if( firstMoved < 0 )
							firstMoved = f;
					}
				}
				previous = std::move( out );
			}
			( pass == 0 ? lastOut : plainOut ) = previous;
			s.end();
		}
		size_t drawn = 0;
		for( size_t i = 0; i < lastOut.size(); i += 4 )
			if( std::fabs( lastOut[ i ] - plainOut[ i ] ) > 1e-3 || std::fabs( lastOut[ i + 1 ] - plainOut[ i + 1 ] ) > 1e-3 )
				++drawn;
		const bool shows = drawn > lastOut.size() / 4 / 100;
		const bool ok    = muted && allHeld && shows;
		char moved[ 48 ] = "";
		if( firstMoved >= 0 )
			std::snprintf( moved, sizeof moved, " (first moved at frame %d)", firstMoved );
		failures += report( ok, quiet, "views: %s through a hold from frame %d to %d, Block Size 16 -> 8 at %d: %s%s; the view covers %.1f%% of the picture", name, k0, last,
		                    change, !muted ? "NOT MUTED" : allHeld ? "held" : "it MOVED", moved, 100.0 * drawn / ( lastOut.size() / 4 ) );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --repeats: Resolume draws each instant two or more times at the same host
// time. An instant drawn three times must be the picture drawn once, to the
// bit, through a knock, a break, a resume, the synthetic spectrum and
// control changes; and it must be CODED once -- the held picture is that
// instant's decode -- so a repeat costs the display and not the coder:
// three draws in under 1.6 times one at 1280x720.
//---------------------------------------------------------------------------
double timeInstants( int repeats, int W, int H )
{
	Session s;
	s.floatOutput = false;
	s.repeats     = repeats;
	if( !s.begin( W, H ) )
		return -1.0;
	std::vector< std::vector< unsigned char > > loop;
	for( int i = 0; i < 4; ++i )
		loop.push_back( buildCard( W, H, i * 7 ) );
	int64_t frame = 0;
	for( ; frame < 10; ++frame )
		s.render( frame, loop[ static_cast< size_t >( frame ) % loop.size() ] );
	glFinish();
	double best = 1e9;
	for( int run = 0; run < 3; ++run )
	{
		const auto start = std::chrono::steady_clock::now();
		for( int i = 0; i < 30; ++i, ++frame )
			s.renderAt( frame );
		glFinish();
		best = std::min( best, std::chrono::duration< double, std::milli >( std::chrono::steady_clock::now() - start ).count() / 30.0 );
	}
	s.end();
	return best;
}

int runRepeats( int W, int H, int perturb = 0, bool quiet = false )
{
	int failures     = 0;
	const int frames = 100;
	Session once, thrice;
	once.repeats   = 1;
	thrice.repeats = 3;
	for( Session* s : { &once, &thrice } )
	{
		Knobs k;
		k.buffer      = sliderForBuffer( 0.5 );
		k.knockLength = sliderForKnock( 1.0 );
		prepare( *s, k, perturb );
		if( !s->begin( W, H ) )
			return report( false, quiet, "repeats: no session" );
	}
	int differing = 0, firstDiffering = -1, mutedFrames = 0;
	for( int f = 0; f < frames; ++f )
	{
		std::vector< float > out[ 2 ];
		int which = 0;
		for( Session* s : { &once, &thrice } )
		{
			if( f == 20 )
				knock( s->plugin );
			if( f == 50 )
				set( s->plugin, "Show Bits", 1.0f );
			if( f == 60 )
				set( s->plugin, "Bit Rate", 0.3f );
			if( f == 70 )
				set( s->plugin, "Block Size", 0.0f );
			feedSpectrum( s->plugin, f );
			s->render( f, movingCard( W, H, f ) );
			out[ which++ ] = s->readBackFloat();
		}
		mutedFrames += once.plugin.MutedForTest() ? 1 : 0;
		if( std::memcmp( out[ 0 ].data(), out[ 1 ].data(), out[ 0 ].size() * sizeof( float ) ) != 0 )
		{
			++differing;
			if( firstDiffering < 0 )
				firstDiffering = f;
		}
	}
	const unsigned long long codedOnce = once.plugin.DecodesForTest(), codedThrice = thrice.plugin.DecodesForTest();
	once.end();
	thrice.end();
	failures += report( differing == 0 && mutedFrames > 0, quiet, "repeats: %d instants, three draws each against one, %d held by a knock: %d differ%s", frames, mutedFrames,
	                    differing, firstDiffering >= 0 ? ( " (first at " + std::to_string( firstDiffering ) + ")" ).c_str() : "" );
	failures += report( codedThrice == codedOnce, quiet, "repeats: coded %llu times drawn three times a frame, %llu drawn once", codedThrice, codedOnce );

	const double one = timeInstants( 1, 1280, 720 ), three = timeInstants( 3, 1280, 720 );
	failures += report( one > 0.0 && three > 0.0 && three < 1.6 * one, quiet, "repeats: at 1280x720 an instant drawn once costs %.2f ms, three times %.2f ms (%.2fx, under 1.6x)", one,
	                    three, three / one );
	return failures;
}

//---------------------------------------------------------------------------
// --glstate
//
// A host keeps its own GL state across a plugin call and draws the rest of
// the composition with what it finds. So before every ProcessOpenGL, every
// piece of state the passes touch is set to something that is NOT its
// default -- blending on and additive, a depth test, a scissor round a
// quarter of the frame, culling everything, texture unit 3 active with a
// texture on each of units 0 to 3, a program, a vertex array, an array
// buffer, pixel pack and unpack buffers, pack and unpack alignments, an
// unpack row length, a clear colour, a read framebuffer that is not the draw
// one -- and read back after it. Every item must come back as it was set, on
// every frame, and the picture must be identical, float for float, to the
// same frames drawn from a clean state: what the host left on must not reach
// the passes. Show Bits on (the display binds four units); the first frame
// allocates every buffer and uploads the tables; a knock at frame 3 on an
// empty buffer, so the last frames show a hold. InitGL and DeInitGL, with
// everything dirty, must leave it as they found it too.
//---------------------------------------------------------------------------
struct GlProbe
{
	GLuint textures[ 4 ] = {};
	GLuint program = 0, vao = 0, arrayBuffer = 0, packBuffer = 0, unpackBuffer = 0;
	GLuint readTexture = 0, readFBO = 0;
	int width = 0, height = 0;
	GLuint drawFBO = 0;

	void make()
	{
		const unsigned char texel[ 4 ] = { 10, 20, 30, 40 };
		for( GLuint& t : textures )
			t = makeTexture( 1, 1, GL_RGBA8, GL_UNSIGNED_BYTE, texel );

		const char* vertex   = "#version 410 core\nlayout( location = 0 ) in vec4 p;\nvoid main() { gl_Position = p; }\n";
		const char* fragment = "#version 410 core\nout vec4 c;\nvoid main() { c = vec4( 1.0 ); }\n";
		const GLuint vs      = glCreateShader( GL_VERTEX_SHADER );
		const GLuint fs      = glCreateShader( GL_FRAGMENT_SHADER );
		glShaderSource( vs, 1, &vertex, nullptr );
		glShaderSource( fs, 1, &fragment, nullptr );
		glCompileShader( vs );
		glCompileShader( fs );
		program = glCreateProgram();
		glAttachShader( program, vs );
		glAttachShader( program, fs );
		glLinkProgram( program );
		glDeleteShader( vs );
		glDeleteShader( fs );

		glGenVertexArrays( 1, &vao );
		GLuint buffers[ 3 ] = {};
		glGenBuffers( 3, buffers );
		arrayBuffer  = buffers[ 0 ];
		packBuffer   = buffers[ 1 ];
		unpackBuffer = buffers[ 2 ];
		for( GLuint b : buffers )
		{
			glBindBuffer( GL_COPY_WRITE_BUFFER, b );
			glBufferData( GL_COPY_WRITE_BUFFER, 64, nullptr, GL_STATIC_DRAW );
		}
		glBindBuffer( GL_COPY_WRITE_BUFFER, 0 );

		readTexture = makeTexture( 1, 1, GL_RGBA8, GL_UNSIGNED_BYTE, texel );
		readFBO     = makeFramebuffer( readTexture );
		glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	}

	void drop()
	{
		glDeleteTextures( 4, textures );
		glDeleteProgram( program );
		glDeleteVertexArrays( 1, &vao );
		const GLuint buffers[ 3 ] = { arrayBuffer, packBuffer, unpackBuffer };
		glDeleteBuffers( 3, buffers );
		glDeleteFramebuffers( 1, &readFBO );
		glDeleteTextures( 1, &readTexture );
	}

	/// Which state to leave dirty: what a host keeps bound between calls
	/// (`kept`), what would change what a pass draws (`reaching`), and an
	/// unpack buffer with a row length (`unpacking`), which would change
	/// what an upload reads.
	bool kept = true, reaching = true, unpacking = true;

	/// What a host might have left: none of it the default.
	void dirty() const
	{
		glBindFramebuffer( GL_DRAW_FRAMEBUFFER, drawFBO );
		glViewport( 0, 0, width, height );//the host's viewport is its output
		if( kept )
		{
			glBindFramebuffer( GL_READ_FRAMEBUFFER, readFBO );
			glClearColor( 0.25f, 0.5f, 0.75f, 1.0f );
			for( int u = 0; u < 4; ++u )
			{
				glActiveTexture( static_cast< GLenum >( GL_TEXTURE0 + u ) );
				glBindTexture( GL_TEXTURE_2D, textures[ u ] );
			}
			glActiveTexture( GL_TEXTURE3 );
			glUseProgram( program );
			glBindVertexArray( vao );
			glBindBuffer( GL_ARRAY_BUFFER, arrayBuffer );
			glBindBuffer( GL_PIXEL_PACK_BUFFER, packBuffer );
			glPixelStorei( GL_PACK_ALIGNMENT, 2 );
			glPixelStorei( GL_UNPACK_ALIGNMENT, 8 );
		}
		if( reaching )
		{
			glEnable( GL_BLEND );
			glBlendFunc( GL_ONE, GL_ONE );
			glEnable( GL_DEPTH_TEST );
			glEnable( GL_SCISSOR_TEST );
			glScissor( 0, 0, width / 2, height / 2 );
			glEnable( GL_CULL_FACE );
			glCullFace( GL_FRONT_AND_BACK );
		}
		if( unpacking )
		{
			glBindBuffer( GL_PIXEL_UNPACK_BUFFER, unpackBuffer );
			glPixelStorei( GL_UNPACK_ROW_LENGTH, 3 );
		}
	}

	/// Each item that did not come back as `dirty` left it (or as `clean`
	/// left it, for what this pass did not dirty).
	std::vector< std::string > changed() const
	{
		std::vector< std::string > out;
		auto integer = [ & ]( const char* name, GLenum what, GLint want ) {
			GLint v = 0;
			glGetIntegerv( what, &v );
			if( v != want )
				out.push_back( std::string( name ) + " " + std::to_string( want ) + " -> " + std::to_string( v ) );
		};
		auto enabled = [ & ]( const char* name, GLenum cap, bool want ) {
			if( ( glIsEnabled( cap ) == GL_TRUE ) != want )
				out.push_back( std::string( name ) + ( want ? " on -> off" : " off -> on" ) );
		};
		auto id = []( GLuint object, bool dirtied ) { return dirtied ? static_cast< GLint >( object ) : 0; };

		GLint viewport[ 4 ] = {};
		glGetIntegerv( GL_VIEWPORT, viewport );
		if( viewport[ 0 ] != 0 || viewport[ 1 ] != 0 || viewport[ 2 ] != width || viewport[ 3 ] != height )
			out.push_back( "viewport" );
		GLfloat clear[ 4 ] = {};
		glGetFloatv( GL_COLOR_CLEAR_VALUE, clear );
		const GLfloat wantClear[ 4 ] = { kept ? 0.25f : 0.0f, kept ? 0.5f : 0.0f, kept ? 0.75f : 0.0f, kept ? 1.0f : 0.0f };
		if( std::memcmp( clear, wantClear, sizeof( clear ) ) != 0 )
			out.push_back( "clear colour" );
		integer( "active texture", GL_ACTIVE_TEXTURE, kept ? GL_TEXTURE3 : GL_TEXTURE0 );
		for( int u = 0; u < 4; ++u )
		{
			glActiveTexture( static_cast< GLenum >( GL_TEXTURE0 + u ) );
			const std::string name = "texture on unit " + std::to_string( u );
			integer( name.c_str(), GL_TEXTURE_BINDING_2D, id( textures[ u ], kept ) );
		}
		glActiveTexture( kept ? GL_TEXTURE3 : GL_TEXTURE0 );
		integer( "program", GL_CURRENT_PROGRAM, id( program, kept ) );
		integer( "vertex array", GL_VERTEX_ARRAY_BINDING, id( vao, kept ) );
		integer( "array buffer", GL_ARRAY_BUFFER_BINDING, id( arrayBuffer, kept ) );
		integer( "pack buffer", GL_PIXEL_PACK_BUFFER_BINDING, id( packBuffer, kept ) );
		integer( "pack alignment", GL_PACK_ALIGNMENT, kept ? 2 : 4 );
		integer( "unpack alignment", GL_UNPACK_ALIGNMENT, kept ? 8 : 4 );
		integer( "draw framebuffer", GL_DRAW_FRAMEBUFFER_BINDING, static_cast< GLint >( drawFBO ) );
		integer( "read framebuffer", GL_READ_FRAMEBUFFER_BINDING, static_cast< GLint >( kept ? readFBO : drawFBO ) );

		enabled( "blend", GL_BLEND, reaching );
		integer( "blend src", GL_BLEND_SRC_RGB, GL_ONE );
		integer( "blend dst", GL_BLEND_DST_RGB, reaching ? GL_ONE : GL_ZERO );
		enabled( "depth test", GL_DEPTH_TEST, reaching );
		enabled( "scissor test", GL_SCISSOR_TEST, reaching );
		if( reaching )
		{
			GLint scissor[ 4 ] = {};
			glGetIntegerv( GL_SCISSOR_BOX, scissor );
			if( scissor[ 0 ] != 0 || scissor[ 1 ] != 0 || scissor[ 2 ] != width / 2 || scissor[ 3 ] != height / 2 )
				out.push_back( "scissor box" );
		}
		enabled( "cull face", GL_CULL_FACE, reaching );
		integer( "cull mode", GL_CULL_FACE_MODE, reaching ? GL_FRONT_AND_BACK : GL_BACK );
		integer( "unpack buffer", GL_PIXEL_UNPACK_BUFFER_BINDING, id( unpackBuffer, unpacking ) );
		integer( "unpack row length", GL_UNPACK_ROW_LENGTH, unpacking ? 3 : 0 );
		return out;
	}

	/// Back to GL's defaults, so the harness's own uploads and reads work.
	static void clean()
	{
		for( int u = 3; u >= 0; --u )
		{
			glActiveTexture( static_cast< GLenum >( GL_TEXTURE0 + u ) );
			glBindTexture( GL_TEXTURE_2D, 0 );
		}
		glUseProgram( 0 );
		glBindVertexArray( 0 );
		glBindBuffer( GL_ARRAY_BUFFER, 0 );
		glBindBuffer( GL_PIXEL_PACK_BUFFER, 0 );
		glBindBuffer( GL_PIXEL_UNPACK_BUFFER, 0 );
		glPixelStorei( GL_PACK_ALIGNMENT, 4 );
		glPixelStorei( GL_UNPACK_ALIGNMENT, 4 );
		glPixelStorei( GL_UNPACK_ROW_LENGTH, 0 );
		glDisable( GL_BLEND );
		glBlendFunc( GL_ONE, GL_ZERO );
		glDisable( GL_DEPTH_TEST );
		glDisable( GL_SCISSOR_TEST );
		glDisable( GL_CULL_FACE );
		glCullFace( GL_BACK );
		glClearColor( 0.0f, 0.0f, 0.0f, 0.0f );
		glBindFramebuffer( GL_FRAMEBUFFER, 0 );
	}
};

int runGlState( int width, int height, bool quiet = false )
{
	constexpr int kFrames = 6;
	constexpr int kKnockAt = 3;

	auto setUp = [ & ]( Session& session ) {
		Knobs k;
		k.showBits    = true;
		k.buffer      = 0.0f;
		k.knockLength = 1.0f;
		k.sensitivity = 0.0f;
		prepare( session, k, 0 );
		return session.begin( width, height );
	};
	auto frameAt = [ & ]( Session& session, int frame ) {
		if( frame == kKnockAt )
			knock( session.plugin );
		return session.render( frame, buildCard( width, height, frame ) );
	};

	std::vector< float > clean;
	{
		Session session;
		if( !setUp( session ) )
			return report( false, quiet, "glstate: no session" );
		for( int frame = 0; frame < kFrames; ++frame )
			frameAt( session, frame );
		clean = session.readBackFloat();
		session.end();
	}

	struct Pass
	{
		const char* name;
		bool kept, reaching, unpacking;
	};
	const Pass passes[] = {
		{ "what a host keeps bound (textures, units, program, arrays, alignments, clear colour, read framebuffer)", true, false, false },
		{ "what would change the passes (blend, depth, scissor, cull)", false, true, false },
		{ "what would change an upload (an unpack buffer, a row length)", false, false, true },
		{ "all of it at once", true, true, true },
	};

	int failures = 0;
	for( const Pass& pass : passes )
	{
		std::vector< std::string > firstChanged;
		int framesChanged = 0, framesFailed = 0;
		std::vector< float > dirty;
		{
			Session session;
			if( !setUp( session ) )
				return report( false, quiet, "glstate: no session" );
			GlProbe probe;
			probe.make();
			probe.width     = width;
			probe.height    = height;
			probe.drawFBO   = session.outputFBO;
			probe.kept      = pass.kept;
			probe.reaching  = pass.reaching;
			probe.unpacking = pass.unpacking;
			GlProbe::clean();
			session.beforeProcess = [ & ] { probe.dirty(); };
			session.afterProcess  = [ & ] {
				const std::vector< std::string > changed = probe.changed();
				if( !changed.empty() )
				{
					++framesChanged;
					if( firstChanged.empty() )
						firstChanged = changed;
				}
				GlProbe::clean();
			};
			for( int frame = 0; frame < kFrames; ++frame )
				if( !frameAt( session, frame ) )
					++framesFailed;
			session.beforeProcess = nullptr;
			session.afterProcess  = nullptr;
			dirty                 = session.readBackFloat();
			probe.drop();
			session.end();
		}

		size_t differing = 0;
		for( size_t i = 0; i < clean.size(); ++i )
			if( clean[ i ] != dirty[ i ] )
				++differing;

		const bool stateOk   = framesChanged == 0;
		const bool pictureOk = differing == 0 && framesFailed == 0;
		failures += report( stateOk, quiet, "glstate, %s: %d of %d draws gave the host back changed state", pass.name, framesChanged, kFrames * std::max( 1, g_repeats ) );
		if( !quiet )
			for( const std::string& item : firstChanged )
				std::printf( "      %s\n", item.c_str() );
		failures += report( pictureOk, quiet, "glstate, %s: against a clean state, %zu of %zu values differ, %d frames failed", pass.name, differing, clean.size(),
		                    framesFailed );
	}

	//InitGL and DeInitGL, with everything dirty: compiling the shaders and
	//making the quad (whose scopes bind a vertex array and an array buffer),
	//and freeing it all, must leave the host's state as it was too.
	{
		Atrac plugin;
		GlProbe probe;
		probe.make();
		probe.width  = width;
		probe.height = height;
		GlProbe::clean();
		probe.drawFBO = 0;
		probe.dirty();
		FFGLViewportStruct viewport = {};
		viewport.width              = static_cast< FFUInt32 >( width );
		viewport.height             = static_cast< FFUInt32 >( height );
		const bool initialised      = plugin.InitGL( &viewport ) == FF_SUCCESS;
		const std::vector< std::string > afterInit = probe.changed();
		GlProbe::clean();
		probe.dirty();
		if( initialised )
			plugin.DeInitGL();
		const std::vector< std::string > afterDeinit = probe.changed();
		GlProbe::clean();
		probe.drop();
		failures += report( initialised && afterInit.empty(), quiet, "glstate, InitGL with all of it at once: %zu items changed%s", afterInit.size(),
		                    initialised ? "" : ", and it failed" );
		if( !quiet )
			for( const std::string& item : afterInit )
				std::printf( "      %s\n", item.c_str() );
		failures += report( afterDeinit.empty(), quiet, "glstate, DeInitGL with all of it at once: %zu items changed", afterDeinit.size() );
		if( !quiet )
			for( const std::string& item : afterDeinit )
				std::printf( "      %s\n", item.c_str() );
	}
	return failures;
}

//---------------------------------------------------------------------------
// --construct
//
// A constructor must take microseconds. Arena 7.29 deinitialises one
// instance on another thread while it constructs the next, and the SDK's
// prototype can be deleted mid-instantiateGL behind a slow constructor. The
// first construction in a process used to open the log: fork a shell for
// `mkdir -p '<folder>'` -- milliseconds, and broken outright by a quote in the
// path -- and write a line.
//
// Run first in its own process (main does so), with ATRAC_LOG_DIR naming a
// folder that does not exist yet (main makes one with a quote in its name
// unless it is set): 50 constructions, the first under a millisecond, no
// folder made by any of them, and after InitGL a log in that folder that
// says the plugin loaded.
//---------------------------------------------------------------------------
int runConstruct( int width, int height )
{
	const char* const dir    = std::getenv( "ATRAC_LOG_DIR" );
	const std::string folder = dir != nullptr ? dir : "";
	struct stat info {};
	if( folder.empty() || ::stat( folder.c_str(), &info ) == 0 )
		return report( false, false, "construct: needs ATRAC_LOG_DIR naming a folder that does not exist yet (main does this)" );

	const int count = 50;
	double first = 0.0, slowest = 0.0;
	std::vector< Atrac* > made;
	for( int i = 0; i < count; ++i )
	{
		const auto start = std::chrono::steady_clock::now();
		made.push_back( new Atrac() );
		const double us = std::chrono::duration< double, std::micro >( std::chrono::steady_clock::now() - start ).count();
		if( i == 0 )
			first = us;
		slowest = std::max( slowest, us );
	}
	const bool noFolder = ::stat( folder.c_str(), &info ) != 0;

	FFGLViewportStruct viewport = {};
	viewport.width              = static_cast< FFUInt32 >( width );
	viewport.height             = static_cast< FFUInt32 >( height );
	const bool initialised      = made[ 0 ]->InitGL( &viewport ) == FF_SUCCESS;
	if( initialised )
		made[ 0 ]->DeInitGL();
	for( Atrac* a : made )
		delete a;

	std::ifstream log( atrac::diag::logPath() );
	std::string line;
	bool loaded = false;
	while( std::getline( log, line ) )
		loaded = loaded || line.find( "plugin loaded" ) != std::string::npos;

	int failures = 0;
	failures += report( first < 1000.0, false, "construct: %d instances, the first %.0f us (under 1000), the slowest %.0f us", count, first, slowest );
	failures += report( noFolder, false, "construct: no log folder made by a constructor" );
	failures += report( loaded && initialised, false, "construct: after InitGL the log is in %s and says the plugin loaded: %s", folder.c_str(), loaded ? "yes" : "no" );
	std::printf( "%s\n", failures == 0 ? "construct: a constructor takes microseconds and touches no file" : "construct: FAILURES" );
	return failures;
}

//---------------------------------------------------------------------------
// Negative controls.
//---------------------------------------------------------------------------
struct NegativeControl
{
	const char* what;
	int failuresSeen;
};

int summariseNegatives( const std::vector< NegativeControl >& controls )
{
	int failures = 0;
	for( const NegativeControl& c : controls )
	{
		const bool ok = c.failuresSeen > 0;
		++g_checks;
		std::printf( "negative %-64s %s  %s\n", c.what, ok ? "it failed" : "it PASSED", verdict( ok ) );
		if( !ok )
		{
			++failures;
			++g_failures;
		}
	}
	std::printf( "%s\n", failures == 0 ? "negative: every perturbed model is caught" : "negative: FAILURES -- a check cannot fail" );
	return failures;
}

/// Run a check against a perturbation quietly, and report whether it failed
/// -- without counting its failures as the run's.
template< typename F >
int caught( F&& check )
{
	const int checks = g_checks, failures = g_failures;
	const int seen   = check();
	g_checks         = checks;
	g_failures       = failures;
	return seen;
}

int runNegativeOffline()
{
	return summariseNegatives( {
		{ "skipmodel: a knock empties the buffer at once", caught( [] { return runSkipModel( codec::kPerturbBufferIgnored, true ); } ) },
		{ "skipmodel: a muted disc refills at 1x", caught( [] { return runSkipModel( codec::kPerturbNoRefill, true ); } ) },
		{ "prime: the detector starts from silence", caught( [] { return runPrime( codec::kPerturbNoPrime, true ); } ) },
	} );
}

int runNegative( int W, int H )
{
	return summariseNegatives( {
		{ "tdac: a rectangular window (the spec's)", caught( [ & ] { return runTdac( W, H, codec::kPerturbRectWindow, true ); } ) },
		{ "budget: the shader spends 5/4 of the budget", caught( [ & ] { return runBudget( W, H, codec::kPerturbOverBudget, true ); } ) },
		{ "budget: the greedy stops at the first increment that does not fit", caught( [ & ] { return runBudget( W, H, codec::kPerturbStopEarly, true ); } ) },
		{ "preecho: short blocks are really long", caught( [ & ] { return runPreecho( W, H, codec::kPerturbShortIsLong, true ); } ) },
		{ "snr: Bit Rate ignored", caught( [ & ] { return runSnr( W, H, codec::kPerturbBitsIgnored, true ); } ) },
		{ "masking: allocation that ignores masking (the spec's)", caught( [ & ] { return runMasking( W, H, codec::kPerturbIgnoreMasking, true ); } ) },
		{ "skip: a knock empties the buffer at once", caught( [ & ] { return runSkip( W, H, codec::kPerturbBufferIgnored, true ); } ) },
		{ "skip: a muted disc refills at 1x", caught( [ & ] { return runSkip( W, H, codec::kPerturbNoRefill, true ); } ) },
		{ "resize: a resize clears the held picture", caught( [ & ] { return runResize( W, H, codec::kPerturbResizeClears, true ); } ) },
	} );
}

} // namespace
