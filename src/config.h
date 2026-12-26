#ifndef FOCUS_MONITOR_CONFIG_H_
#define FOCUS_MONITOR_CONFIG_H_

#include <cmath>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>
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
  // --dry-run: confirm the cascade file loads and the camera opens,
  // then exit, instead of ever opening a preview window or running the
  // detection loop (see main.cpp's own use of this). Lets a setup be
  // health-checked (a systemd ExecStartPre, or just a user confirming
  // their camera index/cascade path are right) from a plain SSH
  // session with no X forwarding at all -- the real run's own display
  // check exists only because cv::namedWindow() needs one, and a dry
  // run never calls that.
  bool dry_run = false;
  // --headless: run the real detection/tracking/alerting/logging loop
  // -- not just --dry-run's one-shot setup check -- without ever
  // calling cv::namedWindow()/cv::imshow(), the same way --dry-run
  // already skips them for its own, different reason (main.cpp's own
  // mandatory display check, further below, is skipped for the same
  // reason --dry-run skips it: nothing it protects is still being
  // called). Detection, tracking, alerting, and session logging have
  // no dependency on a GUI at all -- only the live preview window
  // does -- so requiring one was a real gap for exactly the deployment
  // this project's own systemd packaging already targets: a camera
  // attached to a machine with no desktop session (or a headless box)
  // at all, not just one running unattended behind an *existing*
  // graphical login. README's own systemd section previously had no
  // answer for that case beyond "make sure a graphical session is
  // running first."
  bool headless = false;
};

// Everything in Config, formatted as --dry-run prints it (see main.cpp's
// own use of this) -- the one real way to confirm a --config file's
// settings actually took effect, rather than being silently shadowed by
// a typo'd flag name or a line ParseArgs's own comment-stripping ate
// unexpectedly. Before this existed, confirming that required either
// trusting the file by eye or actually starting a real session and
// watching its behavior (the grace period/alert delay/interval are only
// otherwise observable by waiting on them in real time). Pure
// string-in/string-out like display_format.h's own Format* functions,
// for the same reason: main.cpp itself can't be exercised without a
// camera, so anything worth getting right in what it prints needs to
// live somewhere that can be unit-tested without one.
inline std::string FormatConfigSummary(const Config& config) {
  std::ostringstream out;
  out << "Effective configuration:\n";
  out << "  cascade path: " << (config.cascade_path.empty() ? "(auto-detect)" : config.cascade_path)
      << "\n";
  out << "  camera index: " << config.camera_index << "\n";
  out << "  grace period: " << config.grace_period_seconds << "s\n";
  out << "  alert delay: " << config.alert_delay_seconds << "s\n";
  out << "  alert interval: " << config.alert_interval_seconds << "s\n";
  out << "  session log: "
      << (config.session_log_path.empty() ? "(disabled)" : config.session_log_path) << "\n";
  out << "  min face size: " << config.min_face_size_px << "px\n";
  out << "  max face size: "
      << (config.max_face_size_px == 0 ? std::string("(unbounded)")
                                        : std::to_string(config.max_face_size_px) + "px")
      << "\n";
  out << "  requested camera resolution: "
      << (config.camera_width_px == 0 && config.camera_height_px == 0
              ? std::string("(use camera default)")
              : std::to_string(config.camera_width_px) + "x" +
                    std::to_string(config.camera_height_px))
      << "\n";
  out << "  scale factor: " << config.scale_factor << "\n";
  out << "  min neighbors: " << config.min_neighbors << "\n";
  out << "  max consecutive empty frames: " << config.max_consecutive_empty_frames << "\n";
  out << "  headless: " << (config.headless ? "yes" : "no");
  return out.str();
}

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

// Reads --config PATH's file and flattens it into the same whitespace-
// separated token list ParseArgs's own main loop already expects from
// argv -- see ParseArgs's own comment on how these tokens get merged
// with the real command line, so --camera/--grace-period/etc. behave
// identically whether they came from a file or argv, with no new
// parsing logic of their own. '#' starts a comment that runs to the end
// of its line (even following real content on the same line, so a
// setting can be annotated inline); a line that's empty or all comment
// after that contributes no tokens. Returns std::nullopt (with *error
// set) if the file can't be opened -- a missing or misspelled --config
// path should be a clear, immediate error, not an empty, silently-
// ignored config, the same reason a bad cascade path or session-log
// directory elsewhere in this program is never silently swallowed
// either.
inline std::optional<std::vector<std::string>> ReadConfigFileArgs(const std::string& path,
                                                                    std::string* error) {
  std::ifstream in(path);
  if (!in) {
    *error = "could not open config file: " + path;
    return std::nullopt;
  }
  std::vector<std::string> tokens;
  std::string line;
  while (std::getline(in, line)) {
    const auto comment_start = line.find('#');
    const std::string content = comment_start == std::string::npos ? line : line.substr(0, comment_start);
    std::istringstream line_stream(content);
    std::string token;
    while (line_stream >> token) {
      tokens.push_back(token);
    }
  }
  return tokens;
}

// Expands a leading "~" (bare, or followed by "/...") to home_dir, the
// same shorthand an interactive shell already expands for a value typed
// directly on a real command line -- before this existed, that courtesy
// quietly stopped at the edge of anything NOT typed into an interactive
// shell: a value read back out of a --config file (ReadConfigFileArgs
// above has no shell of its own to do this), or this whole program
// invoked from a context that never runs through a shell at all (a
// systemd unit's plain ExecStart=, a script calling execve() directly
// with a literal argv). Confirmed the gap was real, not just
// theoretical: a --config file setting "--session-log ~/mylog.csv" left
// the tilde completely untouched, reported verbatim in --stats's own
// "No session log found at ~/mylog.csv" error, while the identical value
// typed directly into a real interactive shell's command line already
// worked -- the shell itself had expanded it to an absolute path before
// this program ever saw argv. Deliberately narrow: only a bare "~" or
// "~/..." expands (the one shape every shell's own tilde expansion needs
// no external user-database lookup for either); "~username" (a
// different user's home directory) is left exactly as written rather
// than guessed at. `home_dir == nullptr` or `""` (unset/emptily-set
// HOME) leaves `value` untouched, the same as every caller that doesn't
// care about this at all.
inline std::string ExpandHomeDirTilde(const std::string& value, const char* home_dir) {
  if (home_dir == nullptr || home_dir[0] == '\0') {
    return value;
  }
  if (value == "~") {
    return home_dir;
  }
  if (value.rfind("~/", 0) == 0) {
    return std::string(home_dir) + value.substr(1);
  }
  return value;
}

// The file name ParseArgs below looks for in home_dir when no explicit
// --config flag is given at all -- the same "~/.<toolname>rc"-style
// convention many CLI tools use so a persistent preference never has to
// be typed out on every run. Its own comment at ParseArgs's main body
// explains why its absence isn't an error the way a missing explicit
// --config path is.
constexpr const char* kDefaultConfigFileName = ".focus_monitor.conf";

// Parses argv[1..] (pass argv+1, argc-1 worth of arguments, not argv[0]).
// `home_dir` (typically std::getenv("HOME"), see main.cpp's own call
// site) is used only to look for the default config file described
// below; pass nullptr (the default) to skip that lookup entirely, which
// every test that doesn't care about it already does implicitly.
//
// Accepts at most one bare positional argument (the cascade path, matching
// the original "./focus_monitor [cascade_path]" usage) alongside
// `--camera N`, `--grace-period SECONDS`, `--alert-delay SECONDS`,
// `--alert-interval SECONDS`, `--session-log PATH`, `--no-session-log`,
// `--min-face-size PX`, `--max-face-size PX`, `--width PX`, `--height PX`,
// `--scale-factor FACTOR`, `--min-neighbors N`,
// `--max-consecutive-empty-frames N`, `--stats`, `--dry-run`,
// `--headless`, and `--config PATH`. On
// any error (unknown flag, missing value, a value that doesn't parse as a
// number, a timing value that isn't finite, negative, or too large (see
// kMaxTimingSeconds), a non-positive value for --min-face-size/
// --max-face-size/--width/--height/--min-neighbors/
// --max-consecutive-empty-frames (all six share parse_positive_int's same
// positive-integer check below), a scale factor that isn't finite or
// isn't greater than 1.0, a --max-face-size smaller than --min-face-size,
// a --config path that can't be opened, more than one positional
// argument), returns `ok == false` with a human-readable `error` and an
// unspecified `config`.
//
// --config PATH reads that file via ReadConfigFileArgs above and merges
// its tokens in before the rest of `args`, so every flag it sets behaves
// exactly as if it had been typed on the command line at that position --
// and, since a repeated flag already just overwrites its earlier value as
// this function scans left to right (see the main loop below), any of the
// same flags that actually appear later in `args` (i.e. on the real
// command line, not inside the file) silently take priority over the
// file's own setting, with no separate override mechanism needed. Nothing
// stops --config from appearing anywhere in `args`, same as every other
// flag; a second --config, or one inside the file itself, isn't given any
// special recursive handling -- the latter simply reaches the main loop
// as an ordinary unrecognized flag and is rejected the same way any other
// unknown flag is.
//
// When `args` has no --config at all, ParseArgs looks for
// home_dir/kDefaultConfigFileName instead and, if that file actually
// exists, loads it exactly the same way an explicit --config PATH would
// -- this is what lets a persistent preference skip --config entirely on
// every later run. Unlike an explicit --config, this default file's mere
// absence is expected, ordinary, and not an error (there's often no
// config set up at all); only a default file that exists but can't
// actually be read goes through the same real-error treatment an
// explicit --config already gets, via the exact same ReadConfigFileArgs
// call below. Passing `home_dir == nullptr` (or an empty string) skips
// this lookup entirely, as if no HOME were set.
//
// `home_dir` is also used, via ExpandHomeDirTilde above, to expand a
// leading "~" on --config's own PATH, --session-log's PATH, and a bare
// positional cascade_path -- the same courtesy an interactive shell
// already gives a value typed directly on a real command line, extended
// here to a value read back out of a --config file (which has no shell
// of its own to do this) or to this whole program being invoked from a
// context that never runs through a shell at all.
//
// --help/-h anywhere in `args` short-circuits all of the above: returns
// immediately with `help_requested == true` and `ok == true`, without
// validating (or even looking at) anything else, including --config --
// the same way every other command-line tool lets --help win regardless
// of what else was typed alongside it, rather than first complaining
// about an unrelated bad flag, a missing value, or an unreadable config
// file. --version/-v gets the same treatment (`version_requested ==
// true`, `ok == true`, nothing else inspected), checked just after
// --help so --help still wins if both are passed.
inline ParseArgsResult ParseArgs(const std::vector<std::string>& args, const char* home_dir = nullptr) {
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

  // --config PATH is pulled out of `args` here, before the main loop
  // below ever sees it, so that loop needs no special case for it at
  // all: `effective_args` is just `args` with every "--config PATH" pair
  // removed and the config file's own tokens (if any) spliced in at the
  // front, in file order, ahead of everything that's left of the real
  // command line -- see ParseArgs's own comment above on why that
  // ordering is exactly what gives a same-named CLI flag priority over
  // the file for free.
  std::vector<std::string> effective_args;
  {
    std::string config_path;
    bool have_config_flag = false;
    for (size_t i = 0; i < args.size(); ++i) {
      if (args[i] == "--config") {
        if (i + 1 >= args.size()) {
          result.ok = false;
          result.error = "--config requires a value";
          return result;
        }
        config_path = ExpandHomeDirTilde(args[i + 1], home_dir);
        have_config_flag = true;
        ++i;  // Also skip the value that belongs to this --config.
        continue;
      }
      effective_args.push_back(args[i]);
    }
    // No explicit --config at all: fall back to the default path, but
    // only when it actually exists -- see ParseArgs's own comment above
    // on why its absence is the ordinary case, not an error, unlike an
    // explicit --config PATH the user actually typed. A default file
    // that *does* exist but can't be opened still falls into the same
    // ReadConfigFileArgs() call (and the same error handling) as the
    // explicit case just below, since that failure is just as real
    // either way.
    if (!have_config_flag && home_dir != nullptr && home_dir[0] != '\0') {
      const std::string default_path = std::string(home_dir) + "/" + kDefaultConfigFileName;
      if (std::filesystem::exists(default_path)) {
        config_path = default_path;
        have_config_flag = true;
      }
    }
    if (have_config_flag) {
      std::string file_error;
      const auto file_args = ReadConfigFileArgs(config_path, &file_error);
      if (!file_args) {
        result.ok = false;
        result.error = file_error;
        return result;
      }
      effective_args.insert(effective_args.begin(), file_args->begin(), file_args->end());
    }
  }

  bool have_positional = false;

  auto next_value = [&](size_t& i, const std::string& flag) -> std::optional<std::string> {
    if (i + 1 >= effective_args.size()) {
      result.ok = false;
      result.error = flag + " requires a value";
      return std::nullopt;
    }
    return effective_args[++i];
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

  for (size_t i = 0; i < effective_args.size(); ++i) {
    const std::string& arg = effective_args[i];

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
      result.config.session_log_path = ExpandHomeDirTilde(*value, home_dir);
    } else if (arg == "--no-session-log") {
      result.config.session_log_path.clear();
    } else if (arg == "--stats") {
      result.config.show_stats = true;
    } else if (arg == "--dry-run") {
      result.config.dry_run = true;
    } else if (arg == "--headless") {
      result.config.headless = true;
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
    } else if (arg.rfind("--", 0) == 0 || (arg.size() > 1 && arg[0] == '-')) {
      // Catches a single-dash typo of a real flag (`-camera 5` for
      // `--camera 5`), not just an unrecognized `--`-prefixed one.
      // Before this, `arg.rfind("--", 0) == 0` alone let any
      // single-dash argument fall straight through to the plain
      // positional-argument branch below instead: every flag this
      // program actually defines is double-dash (the two short forms,
      // -h/-v, are already caught by their own dedicated passes above,
      // long before this loop ever runs), so a single-dash argument
      // reaching here is essentially always a mistyped flag, never a
      // real cascade path. Confirmed directly: `-camera 5 --dry-run`
      // used to report "unexpected extra argument: 5" (blaming the
      // flag's own value, read back as a second positional argument,
      // for a problem actually caused by "-camera" one token earlier)
      // instead of naming the real mistake; `-x` alone used to be
      // accepted silently as the cascade path and only surface a
      // confusing "Failed to load face cascade from: -x" much later,
      // in main.cpp, nowhere near where the actual typo was made. A
      // lone "-" (just the dash, nothing after it) is deliberately left
      // out of this check -- `arg.size() > 1` -- and still falls
      // through to the positional branch below: this program has no
      // flag that short, so there's nothing for it to be a typo of.
      result.ok = false;
      result.error = "unknown flag: " + arg;
      return result;
    } else {
      if (have_positional) {
        result.ok = false;
        result.error = "unexpected extra argument: " + arg;
        return result;
      }
      result.config.cascade_path = ExpandHomeDirTilde(arg, home_dir);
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
