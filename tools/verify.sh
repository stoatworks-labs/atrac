#!/usr/bin/env bash
#
# Everything that can be checked without a host, in one go, in the order that
# fails fastest.
#
#   tools/verify.sh
#
# Each check answers a question none of the others can:
#
#   build         a FRESH universal Release build. Not the dev build: CMake
#                 latches the architecture list at the first target, so the
#                 only build worth measuring is one configured from nothing.
#   shaders       does every shader compile, through a real GLSL compiler
#                 (tools/check-shaders.sh, which CI runs too), on the exact
#                 strings `actest --dump-shaders` writes.
#   offline       the checks that need no GL, and their negative controls:
#                   --tables    the BFU rule, the scale-factor law, the window
#                               and basis, the stated transform's own
#                               reconstruction in double, the control laws
#                   --names     nothing a host will silently truncate; the
#                               host reads SW Atrac / AC01 / effect
#                   --skipmodel the disc's arithmetic against the closed form
#                   --prime     no knock on the first frame of a loud clip
#                   --clock     the host's unit decided under repeat draws,
#                               every draw of an instant at one time, the
#                               switch from the wall clock a host step
#   construct     a constructor takes microseconds and makes no folder (in a
#                 process of its own: it times the first construction).
#   physics       every rendering check, at TWO rasters: 320x180, which is
#                 what CI renders at, and 1280x720. Each is measured out of
#                 the picture or the plugin's own allocation texture:
#                   --tdac      unlimited bits: the transform reconstructs the
#                               input within a derived l2 bound, through
#                               long, short and mixed blocks
#                   --budget    every cell spends at most its budget and
#                               wastes less than one increment
#                   --preecho   a step's noise reaches N before it in Long,
#                               3N/8 in Short and Adaptive
#                   --snr       SNR on the rate card rises with Bit Rate
#                   --masking   a masked band is zeroed, coded with Masking off
#                   --skip      a knock breaks playback iff L > B, resuming on
#                               the closed form
#                   --resize    a resize mid-mute keeps the held picture
#                   --alpha     nothing lit where a keyed clip is transparent,
#                               premultiplied colour, a hold holds its alpha
#                   --views     Show Blocks and Show Bits hold with a hold
#                   --repeats   an instant drawn three times is the picture
#                               drawn once, coded once, at under 1.6x the cost
#                   --glstate   the host's GL state comes back as it was, and
#                               none of it reaches the passes
#                   --negative  the coder checks FAIL on a perturbed model
#   pipe          the fleet's --pipe contract: whole frames only, a cue naming
#                 no control refused, and exit 1 -- not a silent 0, not a
#                 SIGPIPE 141 -- on a failed render or a closed stdout.
#   repeat        a moving clip with a knock, the synthetic spectrum and
#                 control cues through --pipe, every frame drawn once and
#                 drawn three times at one host time (as Resolume does): the
#                 two reels identical byte for byte.
#   demo          the browser demo's copy of every shader snippet is still the
#                 plugin's, character for character (demo/tools/check_shaders.py).
#   sweep         does every control change the picture.
#   bench         the render cost, for the record. Not pass/fail.
#   registration  does the bundle contain a plugin at all -- a file-scope
#                 CFFGLPluginInfo nothing names, which a linker may drop while
#                 still producing a bundle that loads and exports plugMain.
#   lipo          is the build really universal.
#   plist         does CFBundleExecutable name the binary that is on disk.
#   codesign      the exact command the release job runs, against a copy.
#   oxbow         a real FFGL host loads the bundle and reports the name, id
#                 and type it sees -- the name field is not null-terminated
#                 and a host truncates silently past 16 characters.
#
set -uo pipefail

cd "$(dirname "$0")/.."

# oxbow, the FFGL test host. It sits beside this repo's checkout -- and from
# a git worktree `..` is the worktrees folder, not Projects/resolume, so the
# main checkout is found through git's common dir as well. OXBOW names the
# binary outright.
OXBOW_REPO=""
for candidate in "../oxbow" \
                 "$(dirname "$(git rev-parse --path-format=absolute --git-common-dir 2>/dev/null)")/../oxbow"; do
	if [ -d "$candidate/build" ]; then
		OXBOW_REPO="$candidate"
		break
	fi
done
OXBOW_REPO="${OXBOW_REPO:-../oxbow}"

BUILD="${BUILD:-build-universal}"
failures=0

step() { printf '\n\033[1m== %s\033[0m\n' "$1"; }
pass() { printf '   \033[32mok\033[0m   %s\n' "$1"; }
fail() { printf '   \033[31mFAIL\033[0m %s\n' "$1"; failures=$(( failures + 1 )); }

step "build (fresh universal Release, $BUILD)"
rm -rf "$BUILD"
if cmake -B "$BUILD" -DCMAKE_BUILD_TYPE=Release >/dev/null 2>&1 \
   && cmake --build "$BUILD" --parallel 4 >/dev/null 2>&1; then
	pass "builds"
else
	fail "build failed -- run: cmake -B $BUILD -DCMAKE_BUILD_TYPE=Release && cmake --build $BUILD"
	exit 1
fi

ACTEST="$BUILD/actest"

step "shaders"
if out=$(tools/check-shaders.sh "$ACTEST" 2>&1); then
	pass "$( printf '%s\n' "$out" | tail -1 | sed 's/^ *//' )"
else
	fail "a shader does not compile"
	printf '%s\n' "$out"
fi

step "offline (no GL)"
for check in tables names skipmodel prime clock negative-offline; do
	if out=$("$ACTEST" --$check 2>&1); then
		# The negative controls' verdict, not the OFFLINE banner after it.
		summary=$( printf '%s\n' "$out" | grep -E '^negative:' | tail -1 )
		[ -n "$summary" ] || summary=$( printf '%s\n' "$out" | grep -v '^$' | grep -v 'checks,' | tail -1 )
		pass "actest --$check: $summary"
	else
		fail "actest --$check"
		printf '%s\n' "$out" | sed 's/^/      /'
	fi
done

step "construct (a process of its own)"
if out=$("$ACTEST" --construct 2>&1); then
	pass "actest --construct: $( printf '%s\n' "$out" | grep -E '^construct:' | tail -1 )"
else
	fail "actest --construct"
	printf '%s\n' "$out" | sed 's/^/      /'
fi

for size in 320x180 1280x720; do
	step "physics at $size"
	for check in tdac budget preecho snr masking skip resize alpha views repeats glstate negative; do
		if out=$("$ACTEST" --$check --size $size 2>&1); then
			pass "actest --$check: $( printf '%s\n' "$out" | grep -v '^$' | grep -v 'checks,' | tail -1 )"
		else
			fail "actest --$check at $size"
			printf '%s\n' "$out" | sed 's/^/      /'
		fi
	done
done

#---------------------------------------------------------------------------
# --pipe, in the fleet's frame format.
#---------------------------------------------------------------------------
step "pipe"
frame=$(( 64 * 36 * 4 ))
raw=$( mktemp ); many=$( mktemp ); cues=$( mktemp )
head -c $(( frame * 5 / 2 )) /dev/zero > "$raw"
head -c $(( frame * 40 )) /dev/zero > "$many"

got=$( "$ACTEST" --pipe --size 64x36 < "$raw" 2>/dev/null | wc -c | tr -d ' ' )
status=${PIPESTATUS[0]}
if [ "$status" -eq 0 ] && [ "$got" = "$(( frame * 2 ))" ]; then
	pass "2.5 frames in, exactly 2 frames out, clean exit"
else
	fail "2.5 frames in gave $got bytes out (want $(( frame * 2 ))), exit $status"
fi

# Read from a file, not a pipe: a writer killed by SIGPIPE would fail the
# pipeline whatever actest did, and the refusal would pass for the wrong reason.
printf '0 No Such Control 0.5\n' > "$cues"
"$ACTEST" --pipe --size 64x36 --script "$cues" < "$raw" >/dev/null 2>&1
status=$?
if [ "$status" -eq 2 ]; then
	pass "a cue naming no parameter is refused (exit 2)"
else
	fail "a cue naming no parameter gave exit $status, not 2"
fi

# A failed render stops the stream with exit 1 and nothing after it. The
# failure is injected by the harness (--fail-render-at), because the plugin
# only fails on input no ffmpeg would send.
got=$( "$ACTEST" --pipe --size 64x36 --fail-render-at 1 < "$raw" 2>/dev/null | wc -c | tr -d ' ' )
status=${PIPESTATUS[0]}
if [ "$status" -eq 1 ] && [ "$got" = "$frame" ]; then
	pass "a failed render at frame 1: exit 1, one frame out"
else
	fail "a failed render at frame 1 gave exit $status and $got bytes (want 1 and $frame)"
fi

# A reader that goes away after one byte: forty frames is far more than a pipe
# buffer holds, so the writes after head leaves must fail. Exit 1, said on
# stderr -- not the 141 of a process SIGPIPE killed before it could say anything.
"$ACTEST" --pipe --size 64x36 < "$many" 2>/dev/null | head -c 1 >/dev/null
status=${PIPESTATUS[0]}
if [ "$status" -eq 1 ]; then
	pass "a closed stdout (head -c 1): exit 1"
else
	fail "a closed stdout gave exit $status, not 1"
fi
rm -f "$raw" "$many" "$cues"

#---------------------------------------------------------------------------
# Repeat draws, end to end: the same reel drawn once and three times a frame.
#---------------------------------------------------------------------------
step "repeat"
clip=$( mktemp ); cues=$( mktemp ); once=$( mktemp ); thrice=$( mktemp )
# 120 frames of 128x72: a diagonal texture that drifts, and a bar that moves.
# On an empty buffer the knock at 30 and the spectrum's kicks hold the
# picture for ten frames each (30, 60, 90) and it resumes after each.
python3 - "$clip" <<'PY'
import sys
W, H, F = 128, 72, 120
with open(sys.argv[1], "wb") as out:
    for f in range(F):
        frame = bytearray(W * H * 4)
        bar = (f * 3) % W
        for y in range(H):
            for x in range(W):
                i = (y * W + x) * 4
                v = 255 if abs(x - bar) < 3 else (x * 7 + y * 13 + f * 5) & 255
                frame[i:i + 4] = bytes((v, (v * 3 + y) & 255, (255 - v + x) & 255, 255))
        out.write(frame)
PY
cat > "$cues" <<'CUES'
0 Buffer 0
0 Knock Length 0.3
0 Knock 0
29 Knock 0
30 Knock 1
31 Knock 0
0 Bit Rate 0.525
69 Bit Rate 0.525
70 Bit Rate 0.3
0 Show Bits 0
89 Show Bits 0
90 Show Bits 1
CUES
"$ACTEST" --pipe --size 128x72 --feed --script "$cues" --repeat 1 < "$clip" > "$once" 2>/dev/null
s1=$?
"$ACTEST" --pipe --size 128x72 --feed --script "$cues" --repeat 3 < "$clip" > "$thrice" 2>/dev/null
s3=$?
bytes=$( wc -c < "$once" | tr -d ' ' )
if [ "$s1" -eq 0 ] && [ "$s3" -eq 0 ] && [ "$bytes" = "$(( 128 * 72 * 4 * 120 ))" ] && cmp -s "$once" "$thrice"; then
	pass "120 frames with a knock, the spectrum and three cues: drawn three times a frame, the same reel to the byte"
else
	fail "drawn once and three times a frame differ (exit $s1 / $s3, $bytes bytes; cmp: $( cmp "$once" "$thrice" 2>&1 | head -1 ))"
fi
rm -f "$clip" "$cues" "$once" "$thrice"

step "demo: the browser copy of the shaders"
# demo/plugin.js cannot include a C++ file, so it carries its own copy of every
# GLSL snippet; the page's claim to run the plugin's own shaders rests on the
# two staying identical, and only this check enforces it.
if [ -f demo/tools/check_shaders.py ]; then
	if out=$(python3 demo/tools/check_shaders.py 2>&1); then
		pass "$( printf '%s\n' "$out" | tail -1 )"
	else
		fail "the demo's shaders have drifted from source/Shaders.cpp"
		printf '%s\n' "$out" | grep -E '^FAIL' | sed 's/^/      /'
	fi
else
	printf '   skipped: no demo/\n'
fi

step "sweep"
if out=$(python3 tools/sweep.py --binary "$ACTEST" 2>/dev/null); then
	pass "$( printf '%s\n' "$out" | tail -1 )"
else
	fail "tools/sweep.py reports a dead control"
	printf '%s\n' "$out" | grep -E '^DEAD|DEAD CONTROLS' | sed 's/^/      /'
fi

step "bench (for the record)"
"$ACTEST" --bench --frames 60 2>&1 | sed -n '3,6p' | sed 's/^/   /'

BUNDLE="$BUILD/Atrac.bundle"
BIN="$BUNDLE/Contents/MacOS/Atrac"

if [ "$(uname)" = "Darwin" ] && [ -d "$BUNDLE" ]; then
	step "registration"
	# `nm ... | grep -q X` FAILS when grep FINDS its match under `set -o pipefail`:
	# grep exits at once, nm takes SIGPIPE, and the pipeline reports failure.
	# Capture and match instead of piping.
	syms=$(nm -gU "$BIN" 2>/dev/null)
	case "$syms" in
		*_plugMain*) pass "exports plugMain" ;;
		*) fail "no plugMain -- the bundle contains no plugin" ;;
	esac

	step "lipo"
	archs=$(lipo -archs "$BIN" 2>/dev/null)
	case "$archs" in *arm64*) pass "arm64 present" ;; *) fail "no arm64 (got: $archs)" ;; esac
	case "$archs" in *x86_64*) pass "x86_64 present" ;; *) fail "no x86_64 (got: $archs) -- a universal build was asked for" ;; esac

	step "plist"
	exe=$(/usr/libexec/PlistBuddy -c "Print :CFBundleExecutable" "$BUNDLE/Contents/Info.plist" 2>/dev/null)
	ident=$(/usr/libexec/PlistBuddy -c "Print :CFBundleIdentifier" "$BUNDLE/Contents/Info.plist" 2>/dev/null)
	if [ -n "$exe" ] && [ -f "$BUNDLE/Contents/MacOS/$exe" ]; then
		pass "CFBundleExecutable ($exe) is on disk"
	else
		fail "CFBundleExecutable is '$exe' but no such binary exists -- codesign will fail after the tag"
	fi
	if [ "$ident" = "com.stoatworks.ffgl.atrac" ]; then
		pass "CFBundleIdentifier is $ident"
	else
		fail "CFBundleIdentifier is '$ident'"
	fi

	step "codesign"
	tmp=$(mktemp -d)
	cp -R "$BUNDLE" "$tmp/" 2>/dev/null
	if codesign --force --sign - --timestamp=none "$tmp/Atrac.bundle" >/dev/null 2>&1; then
		pass "ad-hoc signs (the command the release job runs)"
	else
		fail "ad-hoc signing failed"
	fi
	rm -rf "$tmp"

	step "oxbow"
	OXBOW="${OXBOW:-$OXBOW_REPO/build/oxbow}"
	if [ -x "$OXBOW" ]; then
		probe=$("$OXBOW" probe "$BUNDLE" 2>&1)
		for want in "name:        SW Atrac" "id:          AC01" "type:        effect"; do
			case "$probe" in
				*"$want"*) pass "host sees '$want'" ;;
				*) fail "host does not see '$want' -- see: $OXBOW probe $BUNDLE" ;;
			esac
		done
		self=$("$OXBOW" selftest "$BUNDLE" 2>&1)
		case "$self" in
			*"selftest:    PASS"*) pass "instantiates through plugMain and renders 120 frames" ;;
			*) fail "oxbow selftest did not pass -- see: $OXBOW selftest $BUNDLE" ;;
		esac
	else
		printf '   skipped: oxbow not built at %s\n' "$OXBOW"
	fi
fi

# ---------------------------------------------------------------------------
# Arena presets: the XML compiled into the plugin (presets/arena/**.xml) must be
# what presets/arena.json says, built by the fleet kit in
# stoatworks-backend/resolume-presets. The kit lives outside this repo, so a
# machine without the backend checkout skips the check.
# ---------------------------------------------------------------------------
step "Arena presets"
KIT="${ARENA_PRESETS_KIT:-$HOME/Projects/infrastructure/stoatworks-backend/resolume-presets/arena_presets.py}"
if [[ ! -f "$KIT" ]]; then
	printf '   skipped: no kit at %s -- presets/arena/**.xml is UNCHECKED\n' "$KIT"
elif python3 "$KIT" build . --check >/dev/null 2>&1; then
	pass "presets/arena/**.xml agrees with presets/arena.json"
else
	fail "presets/arena/**.xml is stale: run $KIT build ."
fi

printf '\n'
if [ "$failures" -eq 0 ]; then
	printf '\033[32mall checks passed\033[0m\n'
else
	printf '\033[31m%d check(s) failed\033[0m\n' "$failures"
fi
exit $(( failures > 0 ? 1 : 0 ))
