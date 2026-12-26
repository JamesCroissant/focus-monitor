#include <filesystem>
#include <fstream>
#include <optional>
#include <string>

#include "../src/config.h"
#include "test_framework.h"

namespace {

// RAII helper for the handful of --config tests below that need a real
// file on disk -- ParseArgs's own file-reading path (ReadConfigFileArgs)
// can't be exercised any other way. Mirrors the plain
// std::filesystem::temp_directory_path()+remove() pattern
// tests/test_session_logger.cpp already uses for the same reason.
class TempConfigFile {
 public:
  explicit TempConfigFile(const std::string& contents)
      : path_(std::filesystem::temp_directory_path() / "focus_monitor_test_config.conf") {
    std::ofstream(path_) << contents;
  }
  ~TempConfigFile() { std::filesystem::remove(path_); }
  const std::string& path() const { return path_string_; }

 private:
  std::filesystem::path path_;
  // Cached once, as a std::string, so path() can return a reference
  // without a dangling temporary -- std::filesystem::path::string()
  // itself returns by value.
  std::string path_string_ = path_.string();
};

// RAII helper for the default-config-file tests below: a throwaway
// directory to pass as ParseArgs's `home_dir`, with or without a
// kDefaultConfigFileName ("~/.focus_monitor.conf") file inside it --
// exactly the directory-plus-well-known-filename shape that lookup
// actually needs, which TempConfigFile above (a single arbitrary path)
// can't stand in for.
class TempHomeDir {
 public:
  explicit TempHomeDir(const std::optional<std::string>& default_config_contents = std::nullopt)
      : dir_(std::filesystem::temp_directory_path() / "focus_monitor_test_home") {
    std::filesystem::remove_all(dir_);
    std::filesystem::create_directory(dir_);
    if (default_config_contents) {
      std::ofstream(dir_ / kDefaultConfigFileName) << *default_config_contents;
    }
  }
  ~TempHomeDir() { std::filesystem::remove_all(dir_); }
  const char* path() const { return path_string_.c_str(); }

 private:
  std::filesystem::path dir_;
  std::string path_string_ = dir_.string();
};

void DefaultsWhenNoArgsGiven() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(!result.help_requested);
  CHECK(result.config.cascade_path.empty());
  CHECK(result.config.camera_index == 0);
  CHECK_NEAR(result.config.grace_period_seconds, 2.0, 1e-9);
  CHECK_NEAR(result.config.alert_delay_seconds, 10.0, 1e-9);
  CHECK_NEAR(result.config.alert_interval_seconds, 30.0, 1e-9);
  CHECK(result.config.session_log_path == "focus_sessions.csv");
  CHECK(result.config.min_face_size_px == 60);
  CHECK(result.config.camera_width_px == 0);
  CHECK(result.config.camera_height_px == 0);
}

void MinFaceSizeFlagOverridesTheDefault() {
  const auto result = ParseArgs({"--min-face-size", "120"});
  CHECK(result.ok);
  CHECK(result.config.min_face_size_px == 120);
}

// Fed straight into cv::Size's width/height, where a non-positive
// dimension is nonsensical -- std::stoi parses "0"/"-30" without
// complaint, so this has to be checked explicitly.
void NonPositiveMinFaceSizeIsRejected() {
  CHECK(!ParseArgs({"--min-face-size", "0"}).ok);
  CHECK(!ParseArgs({"--min-face-size", "-30"}).ok);
}

// parse_positive_int's own "consumed != value.size()" check already
// rejects a value like "60abc" exactly the same way --camera's and
// --scale-factor's own trailing-garbage tests cover for their own
// (separately-implemented) numeric parsing -- but until now nothing
// exercised that same, shared check through any of the six flags that
// actually use parse_positive_int (--min-face-size/--max-face-size/
// --width/--height/--min-neighbors/--max-consecutive-empty-frames; the
// last of those already has its own trailing-garbage test, the other
// five didn't).
void MinFaceSizeWithTrailingGarbageIsRejected() {
  CHECK(!ParseArgs({"--min-face-size", "60abc"}).ok);
}

// --width/--height default to 0 ("don't ask", leave the camera at
// whatever it opens with) -- min_face_size_px's own comment already
// names camera resolution as the reason the right face-size value
// varies, but nothing let a user actually set it until now.
void WidthAndHeightFlagsOverrideTheDefault() {
  const auto result = ParseArgs({"--width", "1920", "--height", "1080"});
  CHECK(result.ok);
  CHECK(result.config.camera_width_px == 1920);
  CHECK(result.config.camera_height_px == 1080);
}

void NonPositiveWidthOrHeightIsRejected() {
  CHECK(!ParseArgs({"--width", "0"}).ok);
  CHECK(!ParseArgs({"--width", "-1"}).ok);
  CHECK(!ParseArgs({"--height", "0"}).ok);
  CHECK(!ParseArgs({"--height", "-1"}).ok);
}

void WidthOrHeightWithTrailingGarbageIsRejected() {
  CHECK(!ParseArgs({"--width", "1920px"}).ok);
  CHECK(!ParseArgs({"--height", "1080px"}).ok);
}

// detectMultiScale's scaleFactor/minNeighbors were hardcoded in main.cpp
// until now -- same gap as --min-face-size's own default above, just for
// the other two parameters that tune detection sensitivity.
void ScaleFactorAndMinNeighborsDefaultToTheirPreviousHardcodedValues() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK_NEAR(result.config.scale_factor, 1.1, 1e-9);
  CHECK(result.config.min_neighbors == 4);
}

void ScaleFactorAndMinNeighborsFlagsOverrideTheDefault() {
  const auto result = ParseArgs({"--scale-factor", "1.2", "--min-neighbors", "6"});
  CHECK(result.ok);
  CHECK_NEAR(result.config.scale_factor, 1.2, 1e-9);
  CHECK(result.config.min_neighbors == 6);
}

// A scale factor at or below 1.0 would shrink the search image by
// nothing (or grow it) on every pyramid level detectMultiScale scans --
// the scan never progresses, not just an unwise setting.
void ScaleFactorAtOrBelowOneIsRejected() {
  CHECK(!ParseArgs({"--scale-factor", "1.0"}).ok);
  CHECK(!ParseArgs({"--scale-factor", "0.9"}).ok);
  CHECK(!ParseArgs({"--scale-factor", "-1.1"}).ok);
}

// Same non-finite values NonFiniteTimingValueIsRejected already rejects
// for the timing flags, just for --scale-factor -- std::stod parses all
// three as a clean, no-exception "success" otherwise.
void NonFiniteScaleFactorIsRejected() {
  CHECK(!ParseArgs({"--scale-factor", "nan"}).ok);
  CHECK(!ParseArgs({"--scale-factor", "inf"}).ok);
  CHECK(!ParseArgs({"--scale-factor", "-inf"}).ok);
}

void NonPositiveMinNeighborsIsRejected() {
  CHECK(!ParseArgs({"--min-neighbors", "0"}).ok);
  CHECK(!ParseArgs({"--min-neighbors", "-2"}).ok);
}

void MinNeighborsWithTrailingGarbageIsRejected() {
  CHECK(!ParseArgs({"--min-neighbors", "4abc"}).ok);
}

void ScaleFactorWithTrailingGarbageIsRejected() {
  CHECK(!ParseArgs({"--scale-factor", "1.2abc"}).ok);
}

// max_face_size_px's own default (0) means "unbounded" -- the same
// convention camera_width_px/camera_height_px already use above, not a
// literal zero-pixel cap.
void MaxFaceSizeDefaultsToUnbounded() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(result.config.max_face_size_px == 0);
}

void MaxFaceSizeFlagOverridesTheDefault() {
  const auto result = ParseArgs({"--max-face-size", "400"});
  CHECK(result.ok);
  CHECK(result.config.max_face_size_px == 400);
}

void NonPositiveMaxFaceSizeIsRejected() {
  CHECK(!ParseArgs({"--max-face-size", "0"}).ok);
  CHECK(!ParseArgs({"--max-face-size", "-10"}).ok);
}

void MaxFaceSizeWithTrailingGarbageIsRejected() {
  CHECK(!ParseArgs({"--max-face-size", "400abc"}).ok);
}

// detectMultiScale's [minSize, maxSize] search range would otherwise be
// empty -- silently detecting nothing, rather than reporting the actual
// contradiction. Checked regardless of which flag appears first on the
// command line, since the contradiction itself doesn't depend on that.
void MaxFaceSizeSmallerThanMinFaceSizeIsRejected() {
  const auto smaller_first = ParseArgs({"--max-face-size", "50", "--min-face-size", "60"});
  CHECK(!smaller_first.ok);
  CHECK(smaller_first.error.find("--max-face-size") != std::string::npos);

  const auto larger_first = ParseArgs({"--min-face-size", "60", "--max-face-size", "50"});
  CHECK(!larger_first.ok);
}

// The boundary itself (equal sizes -- a search range of exactly one
// size) is a valid, if unusual, configuration, not a contradiction.
void MaxFaceSizeEqualToMinFaceSizeIsAccepted() {
  const auto result = ParseArgs({"--min-face-size", "60", "--max-face-size", "60"});
  CHECK(result.ok);
}

void SessionLogFlagOverridesTheDefaultPath() {
  const auto result = ParseArgs({"--session-log", "/tmp/my_sessions.csv"});
  CHECK(result.ok);
  CHECK(result.config.session_log_path == "/tmp/my_sessions.csv");
}

void NoSessionLogFlagClearsThePath() {
  const auto result = ParseArgs({"--no-session-log"});
  CHECK(result.ok);
  CHECK(result.config.session_log_path.empty());
}

void StatsFlagDefaultsToFalse() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(!result.config.show_stats);
}

void StatsFlagIsAccepted() {
  const auto result = ParseArgs({"--stats"});
  CHECK(result.ok);
  CHECK(result.config.show_stats);
}

void DryRunFlagDefaultsToFalse() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(!result.config.dry_run);
}

void DryRunFlagIsAccepted() {
  const auto result = ParseArgs({"--dry-run"});
  CHECK(result.ok);
  CHECK(result.config.dry_run);
}

void HeadlessFlagDefaultsToFalse() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(!result.config.headless);
}

void HeadlessFlagIsAccepted() {
  const auto result = ParseArgs({"--headless"});
  CHECK(result.ok);
  CHECK(result.config.headless);
}

// --dry-run and --headless answer different questions (one-shot setup
// check vs. a real session with no window) and nothing stops a caller
// from passing both -- --dry-run's own early exit in main.cpp means
// --headless would simply never matter in that run, not that the two
// are mutually exclusive.
void DryRunAndHeadlessCanBothBeSet() {
  const auto result = ParseArgs({"--dry-run", "--headless"});
  CHECK(result.ok);
  CHECK(result.config.dry_run);
  CHECK(result.config.headless);
}

// --stats reads back the session log; nothing to read if there isn't
// one, so combining it with --no-session-log is a contradiction, not a
// silent no-op.
void StatsFlagCombinedWithNoSessionLogIsRejected() {
  const auto result = ParseArgs({"--stats", "--no-session-log"});
  CHECK(!result.ok);
  CHECK(result.error.find("--stats") != std::string::npos);
}

// Order shouldn't matter -- the same contradiction either way round.
void NoSessionLogCombinedWithStatsFlagIsRejected() {
  const auto result = ParseArgs({"--no-session-log", "--stats"});
  CHECK(!result.ok);
}

// An explicit empty path reaches the exact same "nothing to read back"
// condition as --no-session-log does, without that flag ever being
// passed -- the error must describe the actual condition (an empty
// path), not just name --no-session-log as if that were the only way
// to cause it.
void StatsFlagCombinedWithAnEmptySessionLogPathIsRejected() {
  const auto result = ParseArgs({"--stats", "--session-log", ""});
  CHECK(!result.ok);
  // Not just "--stats" (both the old and new wording would contain
  // that) -- the message has to actually describe an empty path as the
  // problem, since --no-session-log was never passed here.
  CHECK(result.error.find("empty") != std::string::npos);
}

void SessionLogFlagMissingItsValueIsRejected() {
  const auto result = ParseArgs({"--session-log"});
  CHECK(!result.ok);
  CHECK(result.error.find("--session-log") != std::string::npos);
}

// The original "./focus_monitor [cascade_path]" positional-argument usage
// has to keep working exactly as before.
void BarePositionalArgumentIsTheCascadePath() {
  const auto result = ParseArgs({"/some/path/to/cascade.xml"});
  CHECK(result.ok);
  CHECK(result.config.cascade_path == "/some/path/to/cascade.xml");
}

void CameraFlagOverridesTheDefault() {
  const auto result = ParseArgs({"--camera", "2"});
  CHECK(result.ok);
  CHECK(result.config.camera_index == 2);
}

void TimingFlagsOverrideTheirDefaults() {
  const auto result =
      ParseArgs({"--grace-period", "5.5", "--alert-delay", "3", "--alert-interval", "15"});
  CHECK(result.ok);
  CHECK_NEAR(result.config.grace_period_seconds, 5.5, 1e-9);
  CHECK_NEAR(result.config.alert_delay_seconds, 3.0, 1e-9);
  CHECK_NEAR(result.config.alert_interval_seconds, 15.0, 1e-9);
}

// Flags and the one positional argument can appear in any order relative
// to each other.
void PositionalArgumentAndFlagsCanBeMixed() {
  const auto result = ParseArgs({"--camera", "1", "cascade.xml", "--grace-period", "1.5"});
  CHECK(result.ok);
  CHECK(result.config.cascade_path == "cascade.xml");
  CHECK(result.config.camera_index == 1);
  CHECK_NEAR(result.config.grace_period_seconds, 1.5, 1e-9);
}

void UnknownFlagIsRejected() {
  const auto result = ParseArgs({"--not-a-real-flag"});
  CHECK(!result.ok);
  CHECK(result.error.find("--not-a-real-flag") != std::string::npos);
}

// A single-dash typo of a real double-dash flag used to fall straight
// through to the positional-argument branch instead of being rejected
// here -- this program defines no single-dash flag at all (-h/-v are
// caught by their own dedicated passes before this loop ever runs), so
// "-camera" reaching this far is unambiguously a mistake, not a real
// cascade path. Confirmed directly before this fix: this exact input
// reported "unexpected extra argument: 5" (blaming "5", the flag's own
// misread value, as a second positional argument) instead of naming
// "-camera" as the actual problem.
void SingleDashTypoOfARealFlagIsRejectedAsAnUnknownFlag() {
  const auto result = ParseArgs({"-camera", "5"});
  CHECK(!result.ok);
  CHECK(result.error.find("-camera") != std::string::npos);
}

// Same gap, with nothing else on the command line to otherwise trip an
// error -- confirmed directly before this fix: this silently became
// the cascade path, only surfacing as a confusing "Failed to load face
// cascade from: -x" much later in main.cpp, nowhere near the actual
// typo.
void BareSingleDashFlagIsRejectedRatherThanTakenAsTheCascadePath() {
  const auto result = ParseArgs({"-x"});
  CHECK(!result.ok);
  CHECK(result.error.find("-x") != std::string::npos);
}

// A bare "-" (just the dash, nothing after it) isn't a typo of
// anything -- this program defines no flag that short -- so it's left
// to fall through to the ordinary positional-argument branch, same as
// before this fix.
void BareDashAloneIsStillTreatedAsAPositionalArgument() {
  const auto result = ParseArgs({"-"});
  CHECK(result.ok);
  CHECK(result.config.cascade_path == "-");
}

void FlagMissingItsValueIsRejected() {
  const auto result = ParseArgs({"--camera"});
  CHECK(!result.ok);
  CHECK(result.error.find("--camera") != std::string::npos);
}

void NonNumericCameraValueIsRejected() {
  const auto result = ParseArgs({"--camera", "not-a-number"});
  CHECK(!result.ok);
}

void NumericValueWithTrailingGarbageIsRejected() {
  // std::stoi/std::stod would otherwise silently parse the numeric prefix
  // of "2abc" as 2 and ignore the rest -- that's exactly the kind of typo
  // (a stray character after a number) that should be a hard error, not a
  // silently-accepted camera index.
  const auto result = ParseArgs({"--camera", "2abc"});
  CHECK(!result.ok);
}

// Device indices are 0-based, so a negative one is never meaningful --
// unlike an out-of-range-but-non-negative index (which cv::VideoCapture
// itself already rejects at open time with a clear "failed to open"),
// std::stoi happily parses "-1" with no exception at all, so nothing
// stopped it from silently reaching main.cpp as a camera index before
// this check existed.
void NegativeCameraIndexIsRejected() {
  const auto result = ParseArgs({"--camera", "-1"});
  CHECK(!result.ok);
  CHECK(result.error.find("--camera") != std::string::npos);
}

void SecondPositionalArgumentIsRejected() {
  const auto result = ParseArgs({"first.xml", "second.xml"});
  CHECK(!result.ok);
  CHECK(result.error.find("second.xml") != std::string::npos);
}

void LongHelpFlagSetsHelpRequested() {
  const auto result = ParseArgs({"--help"});
  CHECK(result.ok);
  CHECK(result.help_requested);
}

void ShortHelpFlagSetsHelpRequested() {
  const auto result = ParseArgs({"-h"});
  CHECK(result.ok);
  CHECK(result.help_requested);
}

// --help wins regardless of what else is on the command line -- an
// otherwise-invalid flag before or after it must not stop help from
// being recognized, the same way every other command-line tool lets
// --help take priority over the rest of argv instead of first
// complaining about something unrelated.
void HelpFlagTakesPriorityOverAnInvalidFlag() {
  CHECK(ParseArgs({"--not-a-real-flag", "--help"}).help_requested);
  CHECK(ParseArgs({"--help", "--not-a-real-flag"}).help_requested);
  CHECK(ParseArgs({"--camera"}).ok == false);  // sanity: normally an error
  CHECK(ParseArgs({"--camera", "--help"}).help_requested);
}

void LongVersionFlagSetsVersionRequested() {
  const auto result = ParseArgs({"--version"});
  CHECK(result.ok);
  CHECK(result.version_requested);
  CHECK(!result.help_requested);
}

void ShortVersionFlagSetsVersionRequested() {
  const auto result = ParseArgs({"-v"});
  CHECK(result.ok);
  CHECK(result.version_requested);
}

// Same immediate-priority treatment as --help's own test above, just for
// --version instead.
void VersionFlagTakesPriorityOverAnInvalidFlag() {
  CHECK(ParseArgs({"--not-a-real-flag", "--version"}).version_requested);
  CHECK(ParseArgs({"--version", "--not-a-real-flag"}).version_requested);
  CHECK(ParseArgs({"--camera", "--version"}).version_requested);
}

// --help is checked first (see ParseArgs's own comment on the order),
// so when both are somehow passed together, --help should win --
// version_requested must stay false, not just help_requested true.
void HelpFlagTakesPriorityOverVersionFlag() {
  const auto help_then_version = ParseArgs({"--help", "--version"});
  CHECK(help_then_version.help_requested);
  CHECK(!help_then_version.version_requested);

  const auto version_then_help = ParseArgs({"--version", "--help"});
  CHECK(version_then_help.help_requested);
  CHECK(!version_then_help.version_requested);
}

// std::stod parses "nan"/"inf"/"-inf" as a clean, no-exception success --
// none of them mean anything as a duration, and letting one through would
// eventually hit a std::chrono::duration_cast from a double that can't be
// represented as an integer tick count (undefined behavior), not just
// produce a weird but harmless number.
void NonFiniteTimingValueIsRejected() {
  CHECK(!ParseArgs({"--grace-period", "nan"}).ok);
  CHECK(!ParseArgs({"--alert-delay", "inf"}).ok);
  CHECK(!ParseArgs({"--alert-interval", "-inf"}).ok);
}

// A negative duration is just as meaningless as a non-finite one, even
// though std::stod parses "-5" without complaint.
void NegativeTimingValueIsRejected() {
  CHECK(!ParseArgs({"--grace-period", "-1"}).ok);
  CHECK(!ParseArgs({"--alert-delay", "-0.5"}).ok);
  CHECK(!ParseArgs({"--alert-interval", "-30"}).ok);
}

// Zero is a legitimate choice for any of the three (e.g. alert
// immediately, with no grace period at all) -- the boundary itself must
// stay accepted, only values strictly below it should be rejected.
void ZeroTimingValueIsAccepted() {
  const auto result =
      ParseArgs({"--grace-period", "0", "--alert-delay", "0", "--alert-interval", "0"});
  CHECK(result.ok);
  CHECK_NEAR(result.config.grace_period_seconds, 0.0, 1e-9);
  CHECK_NEAR(result.config.alert_delay_seconds, 0.0, 1e-9);
  CHECK_NEAR(result.config.alert_interval_seconds, 0.0, 1e-9);
}

// A huge-but-finite value passes std::isfinite() just like a sane one
// does, but main.cpp's SecondsToDuration() feeds it straight into a
// std::chrono::duration_cast to a nanosecond-resolution, int64_t-backed
// duration -- a value this large overflows that conversion the same way
// (undefined behavior) that NonFiniteTimingValueIsRejected's nan/inf
// values would, just without std::isfinite() around to catch it.
void TimingValueExceedingSaneRangeIsRejected() {
  CHECK(!ParseArgs({"--grace-period", "1e20"}).ok);
  CHECK(!ParseArgs({"--alert-delay", "1e20"}).ok);
  CHECK(!ParseArgs({"--alert-interval", "1e20"}).ok);
}

// Same gap min-face-size/scale-factor/min-neighbors/width/height's own
// tests above already cover for their values -- this was the one
// remaining tunable main.cpp still hardcoded instead of exposing.
void MaxConsecutiveEmptyFramesDefaultsToThirty() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(result.config.max_consecutive_empty_frames == 30);
}

void MaxConsecutiveEmptyFramesFlagOverridesTheDefault() {
  const auto result = ParseArgs({"--max-consecutive-empty-frames", "5"});
  CHECK(result.ok);
  CHECK(result.config.max_consecutive_empty_frames == 5);
}

// Fed straight into ConsecutiveFailureGuard's constructor, where a
// non-positive threshold would mean "give up on literally the first
// empty frame" (0) or never even compile-time-obviously-wrong but
// still nonsensical (negative) -- same category of check
// NonPositiveMinFaceSizeIsRejected already applies to --min-face-size.
void NonPositiveMaxConsecutiveEmptyFramesIsRejected() {
  CHECK(!ParseArgs({"--max-consecutive-empty-frames", "0"}).ok);
  CHECK(!ParseArgs({"--max-consecutive-empty-frames", "-5"}).ok);
}

void MaxConsecutiveEmptyFramesWithTrailingGarbageIsRejected() {
  CHECK(!ParseArgs({"--max-consecutive-empty-frames", "5abc"}).ok);
}

void ConfigFileSetsValuesAsIfTheyWereOnTheCommandLine() {
  const TempConfigFile config("--grace-period 7\n--camera 3\n");
  const auto result = ParseArgs({"--config", config.path()});
  CHECK(result.ok);
  CHECK_NEAR(result.config.grace_period_seconds, 7.0, 1e-9);
  CHECK(result.config.camera_index == 3);
}

// '#' starts a comment to the end of its line, even right after real
// content on the same line -- the same inline-annotation convention
// README.md documents for the real session log's own CSV header check
// and this project's other config-like text, and blank lines (or lines
// that are nothing but a comment) contribute no tokens at all.
void ConfigFileCommentsAndBlankLinesAreIgnored() {
  const TempConfigFile config(
      "# a full-line comment\n"
      "\n"
      "--camera 4  # inline comment after a real setting\n"
      "   \n");
  const auto result = ParseArgs({"--config", config.path()});
  CHECK(result.ok);
  CHECK(result.config.camera_index == 4);
}

// A flag typed on the actual command line always wins over the same
// flag set inside --config's file -- the file only ever fills in
// defaults for whatever the real command line doesn't already specify,
// not the other way around.
void CommandLineFlagOverridesTheSameFlagInTheConfigFile() {
  const TempConfigFile config("--camera 3\n");
  const auto result = ParseArgs({"--config", config.path(), "--camera", "9"});
  CHECK(result.ok);
  CHECK(result.config.camera_index == 9);
}

// The reverse order (the overriding CLI flag typed before --config)
// behaves identically -- the file's own tokens are always spliced in
// ahead of whatever's left of the real command line, regardless of
// where --config itself happened to appear among them.
void CommandLineFlagBeforeConfigStillOverridesIt() {
  const TempConfigFile config("--camera 3\n");
  const auto result = ParseArgs({"--camera", "9", "--config", config.path()});
  CHECK(result.ok);
  CHECK(result.config.camera_index == 9);
}

void MissingConfigFileIsRejected() {
  const auto result = ParseArgs({"--config", "/nonexistent/focus_monitor_test.conf"});
  CHECK(!result.ok);
}

void ConfigFlagMissingItsValueIsRejected() {
  CHECK(!ParseArgs({"--config"}).ok);
}

// A positional cascade path can come from the config file too -- it's
// just another token in the merged list, with no special-casing of its
// own in ReadConfigFileArgs.
void ConfigFileCanSetThePositionalCascadePath() {
  const TempConfigFile config("my_cascade.xml\n");
  const auto result = ParseArgs({"--config", config.path()});
  CHECK(result.ok);
  CHECK(result.config.cascade_path == "my_cascade.xml");
}

// An unrecognized flag inside the config file is rejected the exact same
// way an unrecognized flag on the real command line already is -- no
// separate validation path, since the file's tokens flow through the
// same main loop below.
void UnknownFlagInsideConfigFileIsRejected() {
  const TempConfigFile config("--not-a-real-flag\n");
  const auto result = ParseArgs({"--config", config.path()});
  CHECK(!result.ok);
}

// No --config flag anywhere in args, but a real
// home_dir/.focus_monitor.conf exists: ParseArgs loads it automatically,
// the same "persistent preference, no flag needed" behavior a
// "~/.<toolname>rc" file gives many other CLI tools.
void DefaultConfigFileIsLoadedWhenNoExplicitConfigFlagIsGiven() {
  const TempHomeDir home("--camera 5\n");
  const auto result = ParseArgs({}, home.path());
  CHECK(result.ok);
  CHECK(result.config.camera_index == 5);
}

// The common case: no --config flag, and no default file sitting in
// home_dir either. This has to behave exactly like passing no home_dir
// at all (every other test in this file) -- a missing default config is
// the ordinary, unremarkable state of things, not an error.
void AbsentDefaultConfigFileIsNotAnError() {
  const TempHomeDir home;  // no default_config_contents -- nothing written
  const auto result = ParseArgs({}, home.path());
  CHECK(result.ok);
  CHECK(result.config.camera_index == 0);  // untouched default
}

// An explicit --config PATH always wins outright over the default file
// -- the default lookup only ever runs when args has no --config at
// all (see ParseArgs's own comment), so the default file's setting
// should never even be consulted here.
void ExplicitConfigFlagTakesPriorityOverTheDefaultConfigFile() {
  const TempHomeDir home("--camera 5\n");
  const TempConfigFile explicit_config("--camera 7\n");
  const auto result = ParseArgs({"--config", explicit_config.path()}, home.path());
  CHECK(result.ok);
  CHECK(result.config.camera_index == 7);
}

// A flag typed on the real command line still overrides the same flag
// set via the *default* config file, exactly the same override rule an
// explicit --config's own settings already follow.
void CommandLineFlagOverridesTheDefaultConfigFile() {
  const TempHomeDir home("--camera 5\n");
  const auto result = ParseArgs({"--camera", "9"}, home.path());
  CHECK(result.ok);
  CHECK(result.config.camera_index == 9);
}

// home_dir == nullptr (the default parameter value, and what every
// other test in this file implicitly passes) skips the default-config
// lookup entirely -- confirmed explicitly here rather than only ever
// relying on it being every other test's unstated default.
void NullHomeDirSkipsTheDefaultConfigLookup() {
  const auto result = ParseArgs({});
  CHECK(result.ok);
  CHECK(result.config.camera_index == 0);
}

// An empty home_dir string is treated the same as a null one -- getenv()
// returning "" for an explicitly-but-emptily-set HOME is a real
// possibility this shouldn't crash or misbehave on, not just a
// theoretical input.
void EmptyHomeDirSkipsTheDefaultConfigLookup() {
  const auto result = ParseArgs({}, "");
  CHECK(result.ok);
  CHECK(result.config.camera_index == 0);
}

void ExpandHomeDirTildeExpandsABareTilde() {
  CHECK(ExpandHomeDirTilde("~", "/home/alice") == "/home/alice");
}

void ExpandHomeDirTildeExpandsATildeSlashPrefix() {
  CHECK(ExpandHomeDirTilde("~/notes.csv", "/home/alice") == "/home/alice/notes.csv");
}

// "~bob" (a different user's home directory) is a shell-level lookup
// this function deliberately doesn't attempt -- left exactly as
// written, the same "don't guess at something a real shell needs more
// than just HOME to resolve" reasoning a bare "~" or "~/..." doesn't
// run into.
void ExpandHomeDirTildeLeavesATildeUsernamePrefixAlone() {
  CHECK(ExpandHomeDirTilde("~bob/notes.csv", "/home/alice") == "~bob/notes.csv");
}

void ExpandHomeDirTildeLeavesAnOrdinaryPathAlone() {
  CHECK(ExpandHomeDirTilde("notes.csv", "/home/alice") == "notes.csv");
  CHECK(ExpandHomeDirTilde("/already/absolute/notes.csv", "/home/alice") ==
        "/already/absolute/notes.csv");
}

void ExpandHomeDirTildeLeavesValueAloneWithNullOrEmptyHomeDir() {
  CHECK(ExpandHomeDirTilde("~/notes.csv", nullptr) == "~/notes.csv");
  CHECK(ExpandHomeDirTilde("~/notes.csv", "") == "~/notes.csv");
}

// The three real ParseArgs call sites that feed a user-typed path
// through ExpandHomeDirTilde: --session-log's own value, a bare
// positional cascade_path, and --config's own PATH value -- confirmed
// end to end (not just unit-testing ExpandHomeDirTilde in isolation),
// since what actually matters is that ParseArgs really does call it at
// each of these three places.
void SessionLogFlagExpandsATildePrefix() {
  const TempHomeDir home;
  const auto result = ParseArgs({"--session-log", "~/notes.csv"}, home.path());
  CHECK(result.ok);
  CHECK(result.config.session_log_path == std::string(home.path()) + "/notes.csv");
}

void PositionalCascadePathExpandsATildePrefix() {
  const TempHomeDir home;
  const auto result = ParseArgs({"~/my_cascade.xml"}, home.path());
  CHECK(result.ok);
  CHECK(result.config.cascade_path == std::string(home.path()) + "/my_cascade.xml");
}

void ConfigFlagPathExpandsATildePrefix() {
  const TempHomeDir home;
  // The file itself doesn't need to exist at the expanded path for this
  // test -- a missing file is already covered by MissingConfigFileIsRejected
  // elsewhere; what's being confirmed here is specifically that ParseArgs
  // expanded the tilde before ever trying to open it, which shows up as
  // the error naming the *expanded* path, not the literal "~/..." one.
  const auto result = ParseArgs({"--config", "~/nonexistent.conf"}, home.path());
  CHECK(!result.ok);
  CHECK(result.error.find(std::string(home.path()) + "/nonexistent.conf") != std::string::npos);
}

// Every field below is a tunable a --config file or a command-line flag
// can set -- exercised here with non-default values specifically so a
// field this test forgot to change (and so still printed its default)
// would be indistinguishable from one that genuinely is default, the
// same reasoning MinFaceSizeFlagOverridesTheDefault-style tests already
// apply to ParseArgs itself, just aimed at the formatter instead.
void FormatConfigSummaryIncludesEveryTunableValue() {
  Config config;
  config.cascade_path = "/opt/cascades/face.xml";
  config.camera_index = 2;
  config.grace_period_seconds = 3.5;
  config.alert_delay_seconds = 7.0;
  config.alert_interval_seconds = 15.0;
  config.session_log_path = "/var/log/focus_sessions.csv";
  config.min_face_size_px = 80;
  config.max_face_size_px = 400;
  config.camera_width_px = 1280;
  config.camera_height_px = 720;
  config.scale_factor = 1.2;
  config.min_neighbors = 5;
  config.max_consecutive_empty_frames = 45;
  config.headless = true;

  const std::string summary = FormatConfigSummary(config);
  CHECK(summary.find("/opt/cascades/face.xml") != std::string::npos);
  CHECK(summary.find("camera index: 2") != std::string::npos);
  CHECK(summary.find("grace period: 3.5s") != std::string::npos);
  CHECK(summary.find("alert delay: 7s") != std::string::npos);
  CHECK(summary.find("alert interval: 15s") != std::string::npos);
  CHECK(summary.find("/var/log/focus_sessions.csv") != std::string::npos);
  CHECK(summary.find("min face size: 80px") != std::string::npos);
  CHECK(summary.find("max face size: 400px") != std::string::npos);
  CHECK(summary.find("requested camera resolution: 1280x720") != std::string::npos);
  CHECK(summary.find("scale factor: 1.2") != std::string::npos);
  CHECK(summary.find("min neighbors: 5") != std::string::npos);
  CHECK(summary.find("max consecutive empty frames: 45") != std::string::npos);
  CHECK(summary.find("headless: yes") != std::string::npos);
}

void FormatConfigSummaryShowsAutoDetectForAnEmptyCascadePath() {
  Config config;
  config.cascade_path = "";
  CHECK(FormatConfigSummary(config).find("cascade path: (auto-detect)") != std::string::npos);
}

void FormatConfigSummaryShowsDisabledForAnEmptySessionLogPath() {
  Config config;
  config.session_log_path = "";
  CHECK(FormatConfigSummary(config).find("session log: (disabled)") != std::string::npos);
}

void FormatConfigSummaryShowsUnboundedForAZeroMaxFaceSize() {
  Config config;
  config.max_face_size_px = 0;
  CHECK(FormatConfigSummary(config).find("max face size: (unbounded)") != std::string::npos);
}

void FormatConfigSummaryShowsUseCameraDefaultForZeroWidthAndHeight() {
  Config config;
  config.camera_width_px = 0;
  config.camera_height_px = 0;
  CHECK(FormatConfigSummary(config).find("requested camera resolution: (use camera default)") !=
        std::string::npos);
}

// Both have to be nonzero together to escape the "(use camera default)"
// case above -- confirmed here with only one of the two set, the same
// "don't ask" convention camera_width_px/camera_height_px's own comment
// in config.h already documents for either one alone.
void FormatConfigSummaryShowsTheRequestedResolutionWhenSet() {
  Config config;
  config.camera_width_px = 640;
  config.camera_height_px = 0;
  CHECK(FormatConfigSummary(config).find("requested camera resolution: 640x0") != std::string::npos);
}

void FormatConfigSummaryShowsHeadlessYesWhenSet() {
  Config config;
  config.headless = true;
  CHECK(FormatConfigSummary(config).find("headless: yes") != std::string::npos);
  config.headless = false;
  CHECK(FormatConfigSummary(config).find("headless: no") != std::string::npos);
}

}  // namespace

int main() {
  RUN_TEST(DefaultsWhenNoArgsGiven);
  RUN_TEST(MinFaceSizeFlagOverridesTheDefault);
  RUN_TEST(NonPositiveMinFaceSizeIsRejected);
  RUN_TEST(MinFaceSizeWithTrailingGarbageIsRejected);
  RUN_TEST(WidthAndHeightFlagsOverrideTheDefault);
  RUN_TEST(NonPositiveWidthOrHeightIsRejected);
  RUN_TEST(WidthOrHeightWithTrailingGarbageIsRejected);
  RUN_TEST(ScaleFactorAndMinNeighborsDefaultToTheirPreviousHardcodedValues);
  RUN_TEST(ScaleFactorAndMinNeighborsFlagsOverrideTheDefault);
  RUN_TEST(ScaleFactorAtOrBelowOneIsRejected);
  RUN_TEST(NonFiniteScaleFactorIsRejected);
  RUN_TEST(NonPositiveMinNeighborsIsRejected);
  RUN_TEST(MinNeighborsWithTrailingGarbageIsRejected);
  RUN_TEST(ScaleFactorWithTrailingGarbageIsRejected);
  RUN_TEST(MaxFaceSizeDefaultsToUnbounded);
  RUN_TEST(MaxFaceSizeFlagOverridesTheDefault);
  RUN_TEST(NonPositiveMaxFaceSizeIsRejected);
  RUN_TEST(MaxFaceSizeWithTrailingGarbageIsRejected);
  RUN_TEST(MaxFaceSizeSmallerThanMinFaceSizeIsRejected);
  RUN_TEST(MaxFaceSizeEqualToMinFaceSizeIsAccepted);
  RUN_TEST(SessionLogFlagOverridesTheDefaultPath);
  RUN_TEST(NoSessionLogFlagClearsThePath);
  RUN_TEST(StatsFlagDefaultsToFalse);
  RUN_TEST(StatsFlagIsAccepted);
  RUN_TEST(DryRunFlagDefaultsToFalse);
  RUN_TEST(DryRunFlagIsAccepted);
  RUN_TEST(HeadlessFlagDefaultsToFalse);
  RUN_TEST(HeadlessFlagIsAccepted);
  RUN_TEST(DryRunAndHeadlessCanBothBeSet);
  RUN_TEST(StatsFlagCombinedWithNoSessionLogIsRejected);
  RUN_TEST(NoSessionLogCombinedWithStatsFlagIsRejected);
  RUN_TEST(StatsFlagCombinedWithAnEmptySessionLogPathIsRejected);
  RUN_TEST(SessionLogFlagMissingItsValueIsRejected);
  RUN_TEST(BarePositionalArgumentIsTheCascadePath);
  RUN_TEST(CameraFlagOverridesTheDefault);
  RUN_TEST(TimingFlagsOverrideTheirDefaults);
  RUN_TEST(PositionalArgumentAndFlagsCanBeMixed);
  RUN_TEST(UnknownFlagIsRejected);
  RUN_TEST(SingleDashTypoOfARealFlagIsRejectedAsAnUnknownFlag);
  RUN_TEST(BareSingleDashFlagIsRejectedRatherThanTakenAsTheCascadePath);
  RUN_TEST(BareDashAloneIsStillTreatedAsAPositionalArgument);
  RUN_TEST(FlagMissingItsValueIsRejected);
  RUN_TEST(NonNumericCameraValueIsRejected);
  RUN_TEST(NumericValueWithTrailingGarbageIsRejected);
  RUN_TEST(NegativeCameraIndexIsRejected);
  RUN_TEST(SecondPositionalArgumentIsRejected);
  RUN_TEST(LongHelpFlagSetsHelpRequested);
  RUN_TEST(ShortHelpFlagSetsHelpRequested);
  RUN_TEST(HelpFlagTakesPriorityOverAnInvalidFlag);
  RUN_TEST(LongVersionFlagSetsVersionRequested);
  RUN_TEST(ShortVersionFlagSetsVersionRequested);
  RUN_TEST(VersionFlagTakesPriorityOverAnInvalidFlag);
  RUN_TEST(HelpFlagTakesPriorityOverVersionFlag);
  RUN_TEST(NonFiniteTimingValueIsRejected);
  RUN_TEST(NegativeTimingValueIsRejected);
  RUN_TEST(ZeroTimingValueIsAccepted);
  RUN_TEST(TimingValueExceedingSaneRangeIsRejected);
  RUN_TEST(MaxConsecutiveEmptyFramesDefaultsToThirty);
  RUN_TEST(MaxConsecutiveEmptyFramesFlagOverridesTheDefault);
  RUN_TEST(NonPositiveMaxConsecutiveEmptyFramesIsRejected);
  RUN_TEST(MaxConsecutiveEmptyFramesWithTrailingGarbageIsRejected);
  RUN_TEST(ConfigFileSetsValuesAsIfTheyWereOnTheCommandLine);
  RUN_TEST(ConfigFileCommentsAndBlankLinesAreIgnored);
  RUN_TEST(CommandLineFlagOverridesTheSameFlagInTheConfigFile);
  RUN_TEST(CommandLineFlagBeforeConfigStillOverridesIt);
  RUN_TEST(MissingConfigFileIsRejected);
  RUN_TEST(ConfigFlagMissingItsValueIsRejected);
  RUN_TEST(ConfigFileCanSetThePositionalCascadePath);
  RUN_TEST(UnknownFlagInsideConfigFileIsRejected);
  RUN_TEST(DefaultConfigFileIsLoadedWhenNoExplicitConfigFlagIsGiven);
  RUN_TEST(AbsentDefaultConfigFileIsNotAnError);
  RUN_TEST(ExplicitConfigFlagTakesPriorityOverTheDefaultConfigFile);
  RUN_TEST(CommandLineFlagOverridesTheDefaultConfigFile);
  RUN_TEST(NullHomeDirSkipsTheDefaultConfigLookup);
  RUN_TEST(EmptyHomeDirSkipsTheDefaultConfigLookup);
  RUN_TEST(ExpandHomeDirTildeExpandsABareTilde);
  RUN_TEST(ExpandHomeDirTildeExpandsATildeSlashPrefix);
  RUN_TEST(ExpandHomeDirTildeLeavesATildeUsernamePrefixAlone);
  RUN_TEST(ExpandHomeDirTildeLeavesAnOrdinaryPathAlone);
  RUN_TEST(ExpandHomeDirTildeLeavesValueAloneWithNullOrEmptyHomeDir);
  RUN_TEST(SessionLogFlagExpandsATildePrefix);
  RUN_TEST(PositionalCascadePathExpandsATildePrefix);
  RUN_TEST(ConfigFlagPathExpandsATildePrefix);
  RUN_TEST(FormatConfigSummaryIncludesEveryTunableValue);
  RUN_TEST(FormatConfigSummaryShowsAutoDetectForAnEmptyCascadePath);
  RUN_TEST(FormatConfigSummaryShowsDisabledForAnEmptySessionLogPath);
  RUN_TEST(FormatConfigSummaryShowsUnboundedForAZeroMaxFaceSize);
  RUN_TEST(FormatConfigSummaryShowsUseCameraDefaultForZeroWidthAndHeight);
  RUN_TEST(FormatConfigSummaryShowsTheRequestedResolutionWhenSet);
  RUN_TEST(FormatConfigSummaryShowsHeadlessYesWhenSet);
  return test_framework::FailureCount() == 0 ? 0 : 1;
}
