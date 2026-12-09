#ifndef FOCUS_MONITOR_CONFIG_H_
#define FOCUS_MONITOR_CONFIG_H_

#include <cmath>
#include <optional>
#include <stdexcept>
#include <string>
#include <vector>

// Everything about a run that used to be a hardcoded constant in main.cpp
// (camera index, grace period, alert delay/interval) or a bare positional
// argument (the cascade path) -- gathered in one place and parsed from the
// command line, with no OpenCV dependency, so the parsing logic itself can
// be unit-tested without a camera or a display.
struct Config {
  // Empty means "auto-detect" (see main.cpp's ResolveCascadePath).
  std::string cascade_path;
  int camera_index = 0;
  double grace_period_seconds = 2.0;
  double alert_delay_seconds = 10.0;
  double alert_interval_seconds = 30.0;
  // Where each session's summary line is appended on exit (see
  // session_logger.h). Empty means "don't log" (--no-session-log).
  std::string session_log_path = "focus_sessions.csv";
  // Smallest face (in pixels, both dimensions) detectMultiScale will
  // report, passed straight through as its minSize argument. The right
  // value depends on the camera's resolution and how far it sits from
  // the user -- a value tuned for a close-up laptop webcam is too large
  // for a desk-mounted camera further away, and vice versa.
  int min_face_size_px = 60;
  // Requested camera resolution (--width/--height), passed straight
  // through to cv::VideoCapture::set(CAP_PROP_FRAME_WIDTH/HEIGHT) in
  // main.cpp. 0 means "don't ask" -- leave the camera at whatever
  // resolution it opens with by default, rather than forcing a
  // potentially-unsupported mode on every user who doesn't care.
  // min_face_size_px's own comment already names resolution as the
  // reason the right face-size value varies; this is what was missing
  // to actually act on that instead of just being stuck with the
  // camera's default.
  int camera_width_px = 0;
  int camera_height_px = 0;
  // detectMultiScale's own scaleFactor and minNeighbors parameters,
  // passed straight through as its 3rd/4th arguments. Both were
  // hardcoded in main.cpp until now, with the exact same problem
  // min_face_size_px's own comment above already names for that value:
  // the right tradeoff depends on the camera and lighting a given
  // setup actually has, and there was no way to adjust either without
  // recompiling.
  double scale_factor = 1.1;
  int min_neighbors = 4;
  // detectMultiScale's maxSize argument -- the one remaining parameter
  // of the five it takes (scaleFactor, minNeighbors, minSize now above,
  // this one) that was still left hardcoded: main.cpp never passed a
  // maxSize at all, which OpenCV treats as "no upper bound." 0 means
  // exactly that (unbounded), the same "don't ask" convention
  // camera_width_px/camera_height_px already use above -- most setups
  // never need to cap this, so there was no reason to force a real
  // value on everyone just to get a sentinel other than 0 for "don't
  // care." A user whose frame sometimes contains a large, non-face
  // object detectMultiScale keeps mistaking for one at a large scale
  // now has a way to rule that scale out, the same way min_face_size_px
  // already lets them rule out small false positives.
  int max_face_size_px = 0;
  // --stats: print a summary of session_log_path's history and exit,
  // instead of opening the camera at all (see session_logger.h's
  // ReadSessionLogStats).
  bool show_stats = false;
  // How many consecutive empty frames main.cpp's capture loop tolerates
  // (each retried after a short delay) before giving up and treating
  // the camera as actually disconnected, rather than just having hit a
  // momentary decode hiccup or buffer underrun (see
  // ConsecutiveFailureGuard). Same gap min_face_size_px/scale_factor/
  // min_neighbors/camera_width_px/camera_height_px's own comments above
  // already describe for their own values: this was left hardcoded in
  // main.cpp while almost every other previously-fixed constant in this
  // file was already made configurable, even though the right value is
  // just as environment-dependent -- a USB camera on a slow or shared
  // bus may need more tolerance for transient hiccups than a fast
  // built-in one, and there was no way to adjust it without
  // recompiling.
  int max_consecutive_empty_frames = 30;
};

struct ParseArgsResult {
  bool ok = true;
  // Set when the caller passed --help/-h. Takes priority over every
  // other argument -- main.cpp checks this before looking at `ok` or
  // `config` at all, the same way any other command-line tool treats
  // --help as an immediate, always-available request rather than one
  // more flag that has to coexist with whatever else was typed.
  bool help_requested = false;
  // Set when the caller passed --version/-v (and --help wasn't also
  // given -- see ParseArgs's own comment on the order the two are
  // checked in). Same immediate-priority treatment as help_requested,
  // just one step below it: a user asking "what version is this" is
  // making the same kind of always-available request as --help, not
  // one more flag that has to coexist with everything else on the
  // command line.
  bool version_requested = false;
  std::string error;
  Config config;
};

// Upper bound for --grace-period/--alert-delay/--alert-interval, in
// seconds -- see its one use below for why this exists at all. ~31.7
// years: absurdly larger than any value a real config would ever need,
// but still comfortably inside the range a nanosecond-resolution,
// int64_t-tick-count std::chrono::duration can represent (~292 years),
// which is the actual property this has to hold.
constexpr double kMaxTimingSeconds = 1e9;

// Parses argv[1..] (pass argv+1, argc-1 worth of arguments, not argv[0]).
//
// Accepts at most one bare positional argument (the cascade path, matching
// the original "./focus_monitor [cascade_path]" usage) alongside
// `--camera N`, `--grace-period SECONDS`, `--alert-delay SECONDS`,
// `--alert-interval SECONDS`, `--session-log PATH`, `--no-session-log`,
// `--min-face-size PX`, `--max-face-size PX`, `--width PX`, `--height PX`,
// `--scale-factor FACTOR`, `--min-neighbors N`,
// `--max-consecutive-empty-frames N`, and `--stats`. On any error
// (unknown flag, missing value, a value that doesn't parse as a number, a
// timing value that isn't finite, negative, or too large (see
// kMaxTimingSeconds), a non-positive value for --min-face-size/
// --max-face-size/--width/--height/--min-neighbors/
// --max-consecutive-empty-frames (all six share parse_positive_int's same
// positive-integer check below), a scale factor that isn't finite or
// isn't greater than 1.0, a --max-face-size smaller than --min-face-size,
// more than one positional argument), returns `ok == false` with a
// human-readable `error` and an unspecified `config`.
//
// --help/-h anywhere in `args` short-circuits all of the above: returns
// immediately with `help_requested == true` and `ok == true`, without
// validating (or even looking at) anything else -- the same way every
// other command-line tool lets --help win regardless of what else was
// typed alongside it, rather than first complaining about an unrelated
// bad flag or a missing value. --version/-v gets the same treatment
// (`version_requested == true`, `ok == true`, nothing else inspected),
// checked just after --help so --help still wins if both are passed.
inline ParseArgsResult ParseArgs(const std::vector<std::string>& args) {
  ParseArgsResult result;

  for (const std::string& arg : args) {
    if (arg == "--help" || arg == "-h") {
      result.help_requested = true;
      return result;
    }
  }

  // Checked in its own pass, after --help's but before anything else --
  // --help still wins if both are somehow passed together (asking "what
  // does this program do" is a step above asking "which version is
  // this"), but --version gets the exact same short-circuit treatment
  // --help already does: immediate and always available, not one more
  // flag that has to coexist with the rest of argv.
  for (const std::string& arg : args) {
    if (arg == "--version" || arg == "-v") {
      result.version_requested = true;
      return result;
    }
  }

  bool have_positional = false;

  auto next_value = [&](size_t& i, const std::string& flag) -> std::optional<std::string> {
    if (i + 1 >= args.size()) {
      result.ok = false;
      result.error = flag + " requires a value";
      return std::nullopt;
    }
    return args[++i];
  };

  // Shared by --min-face-size/--width/--height: all three feed a
  // dimension (pixels) into OpenCV APIs (cv::Size, CAP_PROP_FRAME_*)
  // where zero or negative is nonsensical, and std::stoi parses "0"/
  // "-30" without complaint, so each has to check this explicitly.
  auto parse_positive_int = [&](const std::string& flag, const std::string& value) -> std::optional<int> {
    try {
      size_t consumed = 0;
      const int parsed = std::stoi(value, &consumed);
      if (consumed != value.size()) {
        throw std::invalid_argument("trailing characters");
      }
      if (parsed <= 0) {
        throw std::invalid_argument("not positive");
      }
      return parsed;
    } catch (const std::exception&) {
      result.ok = false;
      result.error = flag + " expects a positive integer, got '" + value + "'";
      return std::nullopt;
    }
  };

  for (size_t i = 0; i < args.size(); ++i) {
    const std::string& arg = args[i];

    if (arg == "--camera" || arg == "--grace-period" || arg == "--alert-delay" ||
        arg == "--alert-interval") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      try {
        if (arg == "--camera") {
          size_t consumed = 0;
          const int index = std::stoi(*value, &consumed);
          if (consumed != value->size()) {
            throw std::invalid_argument("trailing characters");
          }
          // Device indices are 0-based; a negative one is never valid and,
          // unlike an out-of-range-but-non-negative index, isn't even
          // worth leaving for cv::VideoCapture to reject at open time with
          // a generic "failed to open" -- this is the same kind of
          // obviously-nonsensical-at-parse-time value --min-face-size/
          // --width/--height already catch for their own (also
          // necessarily non-negative) pixel counts.
          if (index < 0) {
            throw std::invalid_argument("negative camera index");
          }
          result.config.camera_index = index;
        } else {
          size_t consumed = 0;
          const double seconds = std::stod(*value, &consumed);
          if (consumed != value->size()) {
            throw std::invalid_argument("trailing characters");
          }
          // std::stod happily parses "nan"/"inf"/"-inf" as a finite-
          // looking success (no exception, full string consumed), and a
          // negative duration is just as meaningless here -- all three
          // would otherwise flow into a std::chrono::duration_cast from
          // a double that can't be represented as a duration's integer
          // tick count, which is undefined behavior, not just "a weird
          // value that happens to work out." A huge-but-finite value
          // hits the exact same undefined behavior for the exact same
          // reason: main.cpp's Clock::duration is nanosecond-resolution
          // with an int64_t tick count, so anything past roughly 2^63
          // nanoseconds (~292 years) overflows that cast too --
          // reproduced directly with -fsanitize=float-cast-overflow
          // flagging "1e+29 is outside the range of representable
          // values of type 'long int'" for duration_cast's internal
          // double-to-tick-count conversion. kMaxTimingSeconds is
          // nowhere near that boundary (it only has to be larger than
          // any value a real config would ever use), just comfortably
          // on the safe side of it.
          if (!std::isfinite(seconds) || seconds < 0.0 || seconds > kMaxTimingSeconds) {
            throw std::invalid_argument("not a finite number in a sane range");
          }
          if (arg == "--grace-period") {
            result.config.grace_period_seconds = seconds;
          } else if (arg == "--alert-delay") {
            result.config.alert_delay_seconds = seconds;
          } else {
            result.config.alert_interval_seconds = seconds;
          }
        }
      } catch (const std::exception&) {
        result.ok = false;
        result.error = arg + " expects a number, got '" + *value + "'";
        return result;
      }
    } else if (arg == "--session-log") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      result.config.session_log_path = *value;
    } else if (arg == "--no-session-log") {
      result.config.session_log_path.clear();
    } else if (arg == "--stats") {
      result.config.show_stats = true;
    } else if (arg == "--min-face-size") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      const auto px = parse_positive_int(arg, *value);
      if (!px) {
        return result;
      }
      result.config.min_face_size_px = *px;
    } else if (arg == "--width" || arg == "--height") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      const auto px = parse_positive_int(arg, *value);
      if (!px) {
        return result;
      }
      (arg == "--width" ? result.config.camera_width_px : result.config.camera_height_px) = *px;
    } else if (arg == "--max-face-size") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      const auto px = parse_positive_int(arg, *value);
      if (!px) {
        return result;
      }
      result.config.max_face_size_px = *px;
    } else if (arg == "--max-consecutive-empty-frames") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      const auto frames = parse_positive_int(arg, *value);
      if (!frames) {
        return result;
      }
      result.config.max_consecutive_empty_frames = *frames;
    } else if (arg == "--min-neighbors") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      const auto neighbors = parse_positive_int(arg, *value);
      if (!neighbors) {
        return result;
      }
      result.config.min_neighbors = *neighbors;
    } else if (arg == "--scale-factor") {
      const auto value = next_value(i, arg);
      if (!value) {
        return result;
      }
      try {
        size_t consumed = 0;
        const double factor = std::stod(*value, &consumed);
        if (consumed != value->size()) {
          throw std::invalid_argument("trailing characters");
        }
        // detectMultiScale shrinks the search image by this factor
        // between each pyramid level it scans for a face at a
        // different size -- exactly 1.0 (never mind anything below
        // it) would shrink the image by nothing on every level, so
        // the scan never progresses to a smaller size at all. This
        // isn't the same "reaches technically-undefined-behavior"
        // overflow the timing flags guard against above -- it's a
        // plain infinite/no-op scan, but just as nonsensical a value
        // to accept silently.
        if (!std::isfinite(factor) || factor <= 1.0) {
          throw std::invalid_argument("must be greater than 1.0");
        }
        result.config.scale_factor = factor;
      } catch (const std::exception&) {
        result.ok = false;
        result.error = arg + " expects a finite number greater than 1.0, got '" + *value + "'";
        return result;
      }
    } else if (arg.rfind("--", 0) == 0) {
      result.ok = false;
      result.error = "unknown flag: " + arg;
      return result;
    } else {
      if (have_positional) {
        result.ok = false;
        result.error = "unexpected extra argument: " + arg;
        return result;
      }
      result.config.cascade_path = arg;
      have_positional = true;
    }
  }

  // --stats has nothing to read back without a log path -- catching this
  // here, once, instead of leaving ReadSessionLogStats to fail on an
  // empty path with a confusing "no log found at ''" error. An empty
  // path isn't only reachable via --no-session-log: `--session-log ""`
  // gets there too, so the message names the actual condition (an
  // empty path) rather than pointing at one specific way to cause it.
  if (result.config.show_stats && result.config.session_log_path.empty()) {
    result.ok = false;
    result.error =
        "--stats requires a non-empty session log path; it can't be combined with "
        "--no-session-log or an empty --session-log value";
    return result;
  }

  // Checked here, once both flags have definitely been seen, rather than
  // the moment either one is parsed -- --max-face-size can appear before
  // --min-face-size on the command line, and a check made while parsing
  // just one of them would depend on argument order to catch what's
  // actually an order-independent contradiction. max_face_size_px == 0
  // means "unbounded," not "zero," so it's only a real upper bound once
  // it's actually set; a set bound smaller than min_face_size_px leaves
  // detectMultiScale's own [minSize, maxSize] search range empty, which
  // would silently detect nothing at all rather than reporting the
  // contradiction that caused it.
  if (result.config.max_face_size_px > 0 &&
      result.config.max_face_size_px < result.config.min_face_size_px) {
    result.ok = false;
    result.error = "--max-face-size (" + std::to_string(result.config.max_face_size_px) +
                   ") must not be smaller than --min-face-size (" +
                   std::to_string(result.config.min_face_size_px) + ")";
    return result;
  }

  return result;
}

#endif  // FOCUS_MONITOR_CONFIG_H_
