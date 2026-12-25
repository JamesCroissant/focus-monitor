#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

#include "../src/session_logger.h"
#include "test_framework.h"

namespace {

SessionSummary MakeSummary() {
  // 2024-01-02T03:04:05Z, chosen as a fixed, non-round value so the test
  // actually exercises FormatTimestamp's zero-padding instead of
  // coincidentally passing on an all-zero time.
  SessionSummary summary;
  summary.ended_at = std::chrono::system_clock::from_time_t(1704164645);
  summary.duration_seconds = 123.45;
  summary.focus_ratio = 0.876;
  return summary;
}

void FormatsATimestampDurationAndPercentage() {
  const std::string line = FormatSessionSummaryLine(MakeSummary());
  // 123.45 rounds to 123.5 at one decimal place (fixed/setprecision
  // rounds to nearest, and 123.45 isn't exactly representable in binary
  // floating point -- its actual stored value is just above 123.45).
  // alert_count defaults to 0 in MakeSummary(), and is a plain integer
  // (no decimal point, unlike the two fields before it).
  CHECK(line == "2024-01-02T03:04:05Z,123.5,87.6,0");
}

void FormatsANonzeroAlertCount() {
  SessionSummary summary = MakeSummary();
  summary.alert_count = 3;
  const std::string line = FormatSessionSummaryLine(summary);
  CHECK(line == "2024-01-02T03:04:05Z,123.5,87.6,3");
}

void ZeroFocusRatioFormatsAsZeroPercent() {
  SessionSummary summary = MakeSummary();
  summary.focus_ratio = 0.0;
  const std::string line = FormatSessionSummaryLine(summary);
  CHECK(line.find(",0.0") != std::string::npos);
}

void FullFocusRatioFormatsAsHundredPercent() {
  SessionSummary summary = MakeSummary();
  summary.focus_ratio = 1.0;
  const std::string line = FormatSessionSummaryLine(summary);
  CHECK(line.find(",100.0") != std::string::npos);
}

std::string ReadFile(const std::filesystem::path& path) {
  std::ifstream in(path);
  std::ostringstream out;
  out << in.rdbuf();
  return out.str();
}

void AppendingToANewFileWritesHeaderThenOneLine() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_session_log_new.csv";
  std::filesystem::remove(path);

  const bool ok = AppendSessionSummary(path.string(), MakeSummary());
  CHECK(ok);

  const std::string contents = ReadFile(path);
  CHECK(contents ==
        "ended_at,duration_seconds,focus_percent,alert_count\n2024-01-02T03:04:05Z,123.5,87.6,0\n");

  std::filesystem::remove(path);
}

// A pre-existing but entirely empty (0-byte) file is a real precondition
// -- one `mktemp` just created, or one left behind by a previous run
// that crashed right after creating the file but before writing
// anything -- distinct from "doesn't exist" even though both leave
// nothing to read back. Must still get the header: AppendSessionSummary
// used to check existence alone, which treated this exact case as
// "already has a header" and silently produced a header-less CSV.
void AppendingToAPreExistingEmptyFileStillWritesTheHeader() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_session_log_empty.csv";
  std::filesystem::remove(path);
  std::ofstream(path).close();  // create a real, empty file at this path
  CHECK(std::filesystem::exists(path));
  CHECK(std::filesystem::file_size(path) == 0);

  const bool ok = AppendSessionSummary(path.string(), MakeSummary());
  CHECK(ok);

  const std::string contents = ReadFile(path);
  CHECK(contents ==
        "ended_at,duration_seconds,focus_percent,alert_count\n2024-01-02T03:04:05Z,123.5,87.6,0\n");

  std::filesystem::remove(path);
}

void AppendingToAnExistingFileDoesNotDuplicateTheHeader() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_session_log_existing.csv";
  std::filesystem::remove(path);

  CHECK(AppendSessionSummary(path.string(), MakeSummary()));
  SessionSummary second = MakeSummary();
  second.duration_seconds = 10.0;
  second.focus_ratio = 0.5;
  CHECK(AppendSessionSummary(path.string(), second));

  const std::string contents = ReadFile(path);
  // Exactly one header line, followed by exactly the two data lines.
  CHECK(contents == "ended_at,duration_seconds,focus_percent,alert_count\n"
                     "2024-01-02T03:04:05Z,123.5,87.6,0\n"
                     "2024-01-02T03:04:05Z,10.0,50.0,0\n");

  std::filesystem::remove(path);
}

void WritingToAnUnwritableDirectoryFailsWithoutThrowing() {
  const bool ok =
      AppendSessionSummary("/nonexistent_dir_for_focus_monitor_tests/sessions.csv", MakeSummary());
  CHECK(!ok);
}

void ReadingStatsFromAMissingFileReturnsNullopt() {
  const auto stats = ReadSessionLogStats("/nonexistent_dir_for_focus_monitor_tests/sessions.csv");
  CHECK(!stats.has_value());
}

void ReadingStatsFromAHeaderOnlyFileReturnsZeroSessions() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_header_only.csv";
  std::ofstream(path) << "ended_at,duration_seconds,focus_percent\n";

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 0);
  CHECK_NEAR(stats->average_focus_percent, 0.0, 1e-9);
  CHECK_NEAR(stats->average_alert_count, 0.0, 1e-9);

  std::filesystem::remove(path);
}

// The average is weighted by duration, not a plain mean of the two
// percentages -- a 10s@0% session shouldn't cancel out a 90s@100% one
// down to 50%, it should barely move the average at all.
void StatsAverageFocusPercentIsDurationWeighted() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_weighted.csv";
  std::filesystem::remove(path);
  SessionSummary a = MakeSummary();
  a.duration_seconds = 90.0;
  a.focus_ratio = 1.0;
  SessionSummary b = MakeSummary();
  b.duration_seconds = 10.0;
  b.focus_ratio = 0.0;
  CHECK(AppendSessionSummary(path.string(), a));
  CHECK(AppendSessionSummary(path.string(), b));

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 100.0, 1e-9);
  CHECK_NEAR(stats->average_focus_percent, 90.0, 1e-9);

  std::filesystem::remove(path);
}

// All sessions on record have zero duration -- nothing to weight by, so
// the average falls back to 0 instead of a division by zero.
void StatsWithOnlyZeroDurationSessionsAveragesToZero() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_zero_duration.csv";
  std::filesystem::remove(path);
  SessionSummary zero = MakeSummary();
  zero.duration_seconds = 0.0;
  zero.focus_ratio = 1.0;
  CHECK(AppendSessionSummary(path.string(), zero));

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 1);
  CHECK_NEAR(stats->average_focus_percent, 0.0, 1e-9);

  std::filesystem::remove(path);
}

// A malformed line (truncated write, hand-edited file) is skipped rather
// than aborting the whole read or throwing.
void MalformedLineIsSkippedRatherThanAborting() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_malformed.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent\n"
      << "2024-01-02T03:04:05Z,not-a-number,87.6\n"
      << "2024-01-02T03:04:05Z,10.0,50.0\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 1);
  CHECK_NEAR(stats->total_duration_seconds, 10.0, 1e-9);

  std::filesystem::remove(path);
}

// std::stod only parses a leading numeric prefix and silently ignores
// whatever comes after it -- "50.0garbage" "succeeds" as 50.0 with no
// exception at all, so this line would otherwise slip past
// MalformedLineIsSkippedRatherThanAborting's style of check (which only
// covers a field that fails to parse as a number *at all*) without
// actually being a clean, trustworthy field. Must be rejected the same
// way config.h's CLI parsing already rejects a numeric flag value with
// trailing garbage (e.g. "2abc" for --camera).
void LineWithTrailingGarbageAfterANumberIsSkipped() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_trailing_garbage.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent\n"
      << "2024-01-02T03:04:05Z,10.0,50.0garbage\n"
      << "2024-01-02T03:04:05Z,20.0,50.0\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 1);
  CHECK_NEAR(stats->total_duration_seconds, 20.0, 1e-9);

  std::filesystem::remove(path);
}

// std::stod also "succeeds" (no exception, the whole field consumed) on
// "nan"/"inf"/"-inf" -- a value LineWithTrailingGarbageAfterANumberIsSkipped's
// style of check doesn't catch, since there's no trailing garbage to
// notice. Unlike an ordinary malformed line, a NaN here isn't just
// wrong on its own line: added into total_duration_seconds it makes
// every later addition NaN too, so without this check a single such
// line would poison total_duration_seconds (and the average derived
// from it) for the whole file, not just get skipped like the malformed
// lines above.
void LineWithNonFiniteDurationIsSkippedRatherThanPoisoningTheTotal() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_nonfinite.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent\n"
      << "2024-01-02T03:04:05Z,100.0,80.0\n"
      << "2024-01-02T03:04:05Z,nan,50.0\n"
      << "2024-01-02T03:04:05Z,inf,50.0\n"
      << "2024-01-02T03:04:05Z,200.0,60.0\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 300.0, 1e-9);
  CHECK_NEAR(stats->average_focus_percent, 66.666666666666671, 1e-6);

  std::filesystem::remove(path);
}

// Unlike nan/inf, an implausibly large (but perfectly finite) duration
// passes both the consumed-fully check and std::isfinite() -- it's a
// clean, valid-looking number, just an absurd one. main.cpp's --stats
// output casts total_duration_seconds to a long long, which overflows
// (undefined behavior, confirmed directly with
// -fsanitize=float-cast-overflow) once a single line's duration gets
// anywhere near that cast's limits. A negative duration is just as
// nonsensical a session length, even though its magnitude alone
// wouldn't overflow the cast.
void LineWithImplausibleDurationIsSkippedRatherThanOverflowing() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_implausible.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent\n"
      << "2024-01-02T03:04:05Z,100.0,80.0\n"
      << "2024-01-02T03:04:05Z,1e300,50.0\n"
      << "2024-01-02T03:04:05Z,-5.0,50.0\n"
      << "2024-01-02T03:04:05Z,200.0,60.0\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 300.0, 1e-9);
  CHECK_NEAR(stats->average_focus_percent, 66.666666666666671, 1e-6);

  std::filesystem::remove(path);
}

// Every focus_percent this program itself ever writes stays in [0, 100]
// by construction (FocusTracker::FocusRatio() is a plain fraction in
// [0, 1] -- see FormatSessionSummaryLine's own comment), but nothing
// enforced that on the way back in before this test: a hand-edited or
// corrupted line's focus_percent field only needed to be finite and
// fully-consumed, not plausible, so an out-of-range value sailed
// straight into weighted_focus_sum and skewed average_focus_percent
// outside [0, 100] -- without even a "nan" in the printed output to
// hint something was wrong, unlike the non-finite case just above.
void LineWithImplausibleFocusPercentIsSkippedRatherThanSkewingTheAverage() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                      "focus_monitor_test_stats_implausible_focus.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent\n"
      << "2024-01-02T03:04:05Z,100.0,80.0\n"
      << "2024-01-02T03:04:05Z,100.0,999999.0\n"
      << "2024-01-02T03:04:05Z,100.0,-1.0\n"
      << "2024-01-02T03:04:05Z,100.0,60.0\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 200.0, 1e-9);
  CHECK_NEAR(stats->average_focus_percent, 70.0, 1e-9);

  std::filesystem::remove(path);
}

// A plain sum across sessions, not weighted by duration the way
// average_focus_percent is -- a short session with many alerts still
// contributes its full count.
void StatsAggregatesAlertCountAcrossSessions() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_alert_count.csv";
  std::filesystem::remove(path);
  SessionSummary a = MakeSummary();
  a.alert_count = 3;
  SessionSummary b = MakeSummary();
  b.alert_count = 5;
  CHECK(AppendSessionSummary(path.string(), a));
  CHECK(AppendSessionSummary(path.string(), b));

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK(stats->total_alert_count == 8);

  std::filesystem::remove(path);
}

// Unlike average_focus_percent, this is a plain mean (total_alert_count /
// session_count), not duration-weighted -- total_alert_count is already an
// unweighted sum, so a 3-alert session and a 5-alert session each count
// equally toward the average regardless of how long either one ran.
// 8 alerts / 2 sessions = 4.0, not some duration-skewed value.
void AverageAlertCountIsAPlainMeanNotDurationWeighted() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_avg_alert_count.csv";
  std::filesystem::remove(path);
  SessionSummary a = MakeSummary();
  a.duration_seconds = 10.0;
  a.alert_count = 3;
  SessionSummary b = MakeSummary();
  b.duration_seconds = 1000.0;
  b.alert_count = 5;
  CHECK(AppendSessionSummary(path.string(), a));
  CHECK(AppendSessionSummary(path.string(), b));

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK(stats->total_alert_count == 8);
  CHECK_NEAR(stats->average_alert_count, 4.0, 1e-9);

  std::filesystem::remove(path);
}

// A log written before alert_count existed has the old 3-column header
// and 3-column data lines -- both still have to read back cleanly, with
// alert_count simply contributing 0 per line, not treated as malformed
// just because a field added later is missing from data written
// earlier.
void OldThreeColumnLogLinesDefaultAlertCountToZero() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_old_format.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent\n"
      << "2024-01-02T03:04:05Z,100.0,80.0\n"
      << "2024-01-02T03:04:05Z,200.0,60.0\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 300.0, 1e-9);
  CHECK(stats->total_alert_count == 0);

  std::filesystem::remove(path);
}

// Same trailing-garbage hazard as duration/focus_percent
// (LineWithTrailingGarbageAfterANumberIsSkipped above), just on the
// fourth field: std::stoll silently accepts "3garbage" as 3, ignoring
// the rest, unless the full-field-consumed check catches it. A
// malformed alert_count invalidates the whole line, the same strictness
// as a malformed duration or focus_percent gets -- not just a zeroed
// alert_count on an otherwise-counted session.
void LineWithTrailingGarbageAfterAlertCountIsSkipped() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                      "focus_monitor_test_stats_alert_count_garbage.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent,alert_count\n"
      << "2024-01-02T03:04:05Z,100.0,80.0,3garbage\n"
      << "2024-01-02T03:04:05Z,200.0,60.0,5\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 1);
  CHECK_NEAR(stats->total_duration_seconds, 200.0, 1e-9);
  CHECK(stats->total_alert_count == 5);

  std::filesystem::remove(path);
}

// A negative or implausibly large alert_count is just as clearly
// corrupted as an implausible duration or focus_percent -- a real
// session's own alert_count is never negative (main.cpp only ever
// increments it) and never anywhere near kMaxPlausibleAlertCount.
void LineWithImplausibleAlertCountIsSkippedRatherThanSkewingTheTotal() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() /
                                      "focus_monitor_test_stats_alert_count_implausible.csv";
  std::ofstream out(path);
  out << "ended_at,duration_seconds,focus_percent,alert_count\n"
      << "2024-01-02T03:04:05Z,100.0,80.0,4\n"
      << "2024-01-02T03:04:05Z,100.0,80.0,-1\n"
      << "2024-01-02T03:04:05Z,100.0,80.0,99999999999\n"
      << "2024-01-02T03:04:05Z,200.0,60.0,6\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 300.0, 1e-9);
  CHECK(stats->total_alert_count == 10);

  std::filesystem::remove(path);
}

// A CRLF ("\r\n") log -- the convention a hand-edited or Windows-side-
// touched file (Excel, a shared drive, ...) can easily end up with --
// has to parse identically to a plain LF one. std::ofstream on Linux
// never translates '\n' to "\r\n" on its own, so writing a literal
// "\r\n" here is exactly what an actually CRLF-terminated file on disk
// looks like, including the header line.
void CrlfLineEndingsParseTheSameAsPlainLf() {
  const std::filesystem::path path =
      std::filesystem::temp_directory_path() / "focus_monitor_test_stats_crlf.csv";
  std::ofstream out(path, std::ios::binary);
  out << "ended_at,duration_seconds,focus_percent\r\n"
      << "2024-01-02T03:04:05Z,100.0,80.0\r\n"
      << "2024-01-02T03:04:05Z,200.0,60.0\r\n";
  out.close();

  const auto stats = ReadSessionLogStats(path.string());
  CHECK(stats.has_value());
  CHECK(stats->session_count == 2);
  CHECK_NEAR(stats->total_duration_seconds, 300.0, 1e-9);
  CHECK_NEAR(stats->average_focus_percent, 66.666666666666671, 1e-6);

  std::filesystem::remove(path);
}

void SessionLogDirectoryExistsForAPathInAnExistingDirectory() {
  const std::filesystem::path path = std::filesystem::temp_directory_path() / "focus_monitor.csv";
  CHECK(SessionLogDirectoryExists(path.string()));
}

// A bare filename with no directory component at all (std::filesystem::
// path::parent_path() returns empty for one) means "the current
// directory," which always exists -- this has to return true without
// ever touching the filesystem, the same default --session-log path
// (just "focus_sessions.csv") this program itself ships with.
void SessionLogDirectoryExistsForABareFilenameWithNoDirectoryComponent() {
  CHECK(SessionLogDirectoryExists("focus_sessions.csv"));
}

void SessionLogDirectoryDoesNotExistForANonexistentDirectory() {
  CHECK(!SessionLogDirectoryExists("/nonexistent_dir_for_focus_monitor_tests/log.csv"));
}

}  // namespace

int main() {
  RUN_TEST(FormatsATimestampDurationAndPercentage);
  RUN_TEST(FormatsANonzeroAlertCount);
  RUN_TEST(ZeroFocusRatioFormatsAsZeroPercent);
  RUN_TEST(FullFocusRatioFormatsAsHundredPercent);
  RUN_TEST(AppendingToANewFileWritesHeaderThenOneLine);
  RUN_TEST(AppendingToAPreExistingEmptyFileStillWritesTheHeader);
  RUN_TEST(AppendingToAnExistingFileDoesNotDuplicateTheHeader);
  RUN_TEST(WritingToAnUnwritableDirectoryFailsWithoutThrowing);
  RUN_TEST(ReadingStatsFromAMissingFileReturnsNullopt);
  RUN_TEST(ReadingStatsFromAHeaderOnlyFileReturnsZeroSessions);
  RUN_TEST(StatsAverageFocusPercentIsDurationWeighted);
  RUN_TEST(StatsWithOnlyZeroDurationSessionsAveragesToZero);
  RUN_TEST(MalformedLineIsSkippedRatherThanAborting);
  RUN_TEST(LineWithTrailingGarbageAfterANumberIsSkipped);
  RUN_TEST(LineWithNonFiniteDurationIsSkippedRatherThanPoisoningTheTotal);
  RUN_TEST(LineWithImplausibleDurationIsSkippedRatherThanOverflowing);
  RUN_TEST(LineWithImplausibleFocusPercentIsSkippedRatherThanSkewingTheAverage);
  RUN_TEST(StatsAggregatesAlertCountAcrossSessions);
  RUN_TEST(AverageAlertCountIsAPlainMeanNotDurationWeighted);
  RUN_TEST(OldThreeColumnLogLinesDefaultAlertCountToZero);
  RUN_TEST(LineWithTrailingGarbageAfterAlertCountIsSkipped);
  RUN_TEST(LineWithImplausibleAlertCountIsSkippedRatherThanSkewingTheTotal);
  RUN_TEST(CrlfLineEndingsParseTheSameAsPlainLf);
  RUN_TEST(SessionLogDirectoryExistsForAPathInAnExistingDirectory);
  RUN_TEST(SessionLogDirectoryExistsForABareFilenameWithNoDirectoryComponent);
  RUN_TEST(SessionLogDirectoryDoesNotExistForANonexistentDirectory);
  return test_framework::FailureCount() == 0 ? 0 : 1;
}
