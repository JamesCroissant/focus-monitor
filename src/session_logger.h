#ifndef FOCUS_MONITOR_SESSION_LOGGER_H_
#define FOCUS_MONITOR_SESSION_LOGGER_H_

#include <chrono>
#include <cmath>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <optional>
#include <sstream>
#include <string>

// Records a one-line CSV summary of each session (how long it ran and what
// fraction of it was spent focused) to a log file on exit, so focus trends
// can be reviewed across runs instead of only ever seeing the live
// session's numbers on screen right before the window closes.
struct SessionSummary {
  std::chrono::system_clock::time_point ended_at;
  double duration_seconds = 0.0;
  // Fraction of the session spent focused, in [0, 1] (FocusTracker's
  // FocusRatio()).
  double focus_ratio = 0.0;
  // How many times AlertScheduler::ShouldAlert() returned true during
  // this session -- a count of distraction *episodes* noticed loudly
  // enough to alert on, not the same thing focus_ratio already reports.
  // Two sessions can share the same focus_ratio while telling very
  // different stories: one long unbroken unfocused stretch alerts only
  // a handful of times (one AlertScheduler::ShouldAlert() dely, then a
  // slow repeat_interval trickle), while the same total unfocused time
  // split across many short episodes -- getting up, coming back, losing
  // focus again -- resets AlertScheduler on every return to focus and
  // re-fires its initial delay each time, alerting far more often for
  // the same focus_ratio. Until now that distinction was never recorded
  // anywhere, so a user reviewing --stats across sessions had no way to
  // tell which of those two very different patterns they'd actually had.
  int alert_count = 0;
};

namespace session_logger_internal {

inline std::string FormatTimestamp(std::chrono::system_clock::time_point tp) {
  const std::time_t time = std::chrono::system_clock::to_time_t(tp);
  std::tm tm_buf{};
  gmtime_r(&time, &tm_buf);
  std::ostringstream out;
  out << std::put_time(&tm_buf, "%Y-%m-%dT%H:%M:%SZ");
  return out.str();
}

}  // namespace session_logger_internal

// One CSV line (no trailing newline): ISO-8601 UTC end timestamp, session
// duration in seconds (1 decimal), focus ratio as a 0-100 percentage
// (1 decimal), and the number of times an alert fired (a plain integer,
// not a percentage or a duration -- no decimal point).
inline std::string FormatSessionSummaryLine(const SessionSummary& summary) {
  std::ostringstream out;
  out << session_logger_internal::FormatTimestamp(summary.ended_at) << "," << std::fixed
      << std::setprecision(1) << summary.duration_seconds << "," << std::fixed
      << std::setprecision(1) << (summary.focus_ratio * 100.0) << "," << summary.alert_count;
  return out.str();
}

// Summary of everything AppendSessionSummary has ever written to one log
// file -- the read-back counterpart to it, so a user actually has a way
// to see focus trends across sessions instead of only ever seeing one
// session's own numbers on screen right before the window closes.
struct SessionLogStats {
  int session_count = 0;
  double total_duration_seconds = 0.0;
  // Duration-weighted average focus percentage across all sessions, in
  // [0, 100] -- a 10-minute session at 90% should count for more than a
  // 10-second one at 10%, so this isn't a plain arithmetic mean of the
  // per-session percentages. 0 when there are no sessions yet, or when
  // every session on record happens to have zero duration (nothing to
  // weight by).
  double average_focus_percent = 0.0;
  // Sum of every session's own SessionSummary::alert_count on record.
  // A plain sum, not weighted by duration like average_focus_percent --
  // an alert count is already an absolute count of distraction episodes,
  // not a rate that needs normalizing against how long the session ran.
  // A log written before this field existed (just "ended_at,
  // duration_seconds,focus_percent") has no alert_count to read back at
  // all; ReadSessionLogStats treats every such line as contributing 0,
  // the same "can't tell, so don't pretend otherwise" default this field
  // would already report for an actual zero-alert session.
  long long total_alert_count = 0;
  // Plain arithmetic mean of alert_count across sessions (total_alert_count
  // / session_count) -- unlike average_focus_percent, this has no reason to
  // be duration-weighted: total_alert_count is already an unweighted sum
  // (see its own comment above for why), so dividing that sum by how many
  // sessions it came from is itself already a plain mean, not something
  // that a longer session should count for more of. 0 when there are no
  // sessions yet, the same "nothing to divide by" default
  // average_focus_percent already uses for its own empty-log case.
  double average_alert_count = 0.0;
};

// Upper bound on a single session's duration_seconds field, in seconds
// (~31.7 years) -- mirrors config.h's own kMaxTimingSeconds, and for the
// same reason: no real focus-monitor session will ever come anywhere
// close to it, but main.cpp's --stats output casts total_duration_seconds
// to a long long, and a finite-but-implausibly-large value (a hand-edited
// log line, say) overflows that cast -- undefined behavior, not just a
// weird-looking number -- confirmed directly with
// -fsanitize=float-cast-overflow flagging exactly that on a "1e300"
// duration field. A single such line passes both the earlier consumed-
// fully and isfinite() checks (it's a clean, finite number, just an
// absurd one), so neither of those catches it; this bound does.
// Negative durations are rejected by the same check -- never legitimate
// either, and cheap to cover alongside the upper bound.
constexpr double kMaxPlausibleDurationSeconds = 1e9;

// Upper bound on a single session's alert_count field -- absurdly larger
// than any real session could ever reach (AlertScheduler's own fastest
// possible cadence is once per processed camera frame, with
// --alert-interval 0 -- see its own comment -- and even a multi-day
// session at a typical ~30fps comes nowhere close to this), but still
// comfortably representable after being parsed and summed across many
// sessions into SessionLogStats::total_alert_count without that running
// total itself growing implausible. A finite, fully-consumed, non-
// negative integer larger than this is just as clearly corrupted data
// as the kMaxPlausibleDurationSeconds case right above it.
constexpr long long kMaxPlausibleAlertCount = 1'000'000'000;

// Reads back every line AppendSessionSummary has ever appended to `path`
// and summarizes it. Returns std::nullopt if `path` doesn't exist or
// can't be opened -- distinct from a SessionLogStats with
// session_count == 0, which means the file exists (e.g. just the header,
// or empty) but has no actual session lines yet. A line that doesn't
// parse as "text,number,number" (a truncated write, a hand-edited file)
// is skipped rather than aborting the whole read.
inline std::optional<SessionLogStats> ReadSessionLogStats(const std::string& path) {
  std::ifstream in(path);
  if (!in) {
    return std::nullopt;
  }

  SessionLogStats stats;
  double weighted_focus_sum = 0.0;
  std::string line;
  bool first_line = true;
  while (std::getline(in, line)) {
    // std::getline splits strictly on '\n' -- a line from a CRLF
    // ("\r\n") file, the convention a hand-edited or Windows-side-
    // touched log (Excel, a shared drive, ...) can easily end up with,
    // keeps its trailing '\r' attached to whatever it reads as its
    // last field. That's not just cosmetic: a data line's last field
    // is focus_percent, and "50.0\r" fails the std::stod `consumed ==
    // size()` check right below the exact same way "50.0garbage"
    // already does on purpose -- except here every single line in an
    // otherwise perfectly valid log ends up silently skipped as
    // malformed, confirmed directly: a two-line CRLF log (header +
    // one valid 100.0/50.0 session) reported "Sessions recorded: 0"
    // through the real --stats path. Stripping a trailing '\r' here,
    // once, handles both line-ending conventions identically; a file
    // that's actually LF-only never has one to strip.
    if (!line.empty() && line.back() == '\r') {
      line.pop_back();
    }
    // Recognizes both the original 3-column header and the current
    // 4-column one (with alert_count) -- a log file written before
    // alert_count existed still has the old header line verbatim, and
    // this function has no reason to treat that as malformed just
    // because a newer field was added after it was written.
    const bool is_header = first_line && (line == "ended_at,duration_seconds,focus_percent" ||
                                           line == "ended_at,duration_seconds,focus_percent,alert_count");
    first_line = false;
    if (is_header || line.empty()) {
      continue;
    }

    const auto first_comma = line.find(',');
    const auto second_comma =
        first_comma == std::string::npos ? std::string::npos : line.find(',', first_comma + 1);
    if (first_comma == std::string::npos || second_comma == std::string::npos) {
      continue;
    }
    // A third comma, introducing alert_count, is optional -- a line
    // written before that field existed has only "text,number,number"
    // and ends right after focus_percent, which is exactly as valid a
    // line as it always was; its missing alert_count is handled below,
    // after focus_percent itself is confirmed to parse cleanly.
    const auto third_comma = line.find(',', second_comma + 1);
    try {
      const std::string duration_field = line.substr(first_comma + 1, second_comma - first_comma - 1);
      const std::string focus_percent_field = third_comma == std::string::npos
                                                    ? line.substr(second_comma + 1)
                                                    : line.substr(second_comma + 1, third_comma - second_comma - 1);
      // std::stod only parses a leading numeric prefix and otherwise
      // ignores the rest of the string -- "50.0garbage" "succeeds" as
      // 50.0 with no exception at all, silently accepting a line this
      // function's own job is to treat as malformed (the same
      // trailing-garbage case config.h's CLI parsing already rejects
      // for its own numeric flags, e.g. "2abc" for --camera). Checking
      // that the whole field was consumed catches that, the same way
      // config.h's `consumed != value.size()` check does.
      std::size_t duration_consumed = 0;
      const double duration = std::stod(duration_field, &duration_consumed);
      if (duration_consumed != duration_field.size()) {
        continue;
      }
      std::size_t focus_percent_consumed = 0;
      const double focus_percent = std::stod(focus_percent_field, &focus_percent_consumed);
      if (focus_percent_consumed != focus_percent_field.size()) {
        continue;
      }
      // std::stod also "succeeds" (full field consumed, no exception) on
      // "nan"/"inf"/"-inf" -- config.h's own comment on its timing flags
      // already names this exact hazard for the CLI parsing side, but a
      // hand-edited or truncated-write log line can carry the same values
      // straight into this file's own arithmetic. Unlike a plain garbage
      // value, which would just be skipped by the checks above, a NaN
      // here doesn't stay confined to the line it came from: added into
      // total_duration_seconds it makes every later addition NaN too, so
      // one such line silently turns the whole log's "Total tracked
      // time" into "nan" even though every other session on record is
      // perfectly valid. Rejecting it here keeps it a per-line skip
      // instead of a whole-file poison.
      if (!std::isfinite(duration) || !std::isfinite(focus_percent)) {
        continue;
      }
      // A finite but implausible duration (negative, or large enough to
      // overflow main.cpp's --stats cast to long long -- see
      // kMaxPlausibleDurationSeconds's own comment) is just as malformed
      // as a non-finite one; the checks above only ever confirmed it
      // parses cleanly as *some* number, not that the number itself
      // makes sense as a session length.
      if (duration < 0.0 || duration > kMaxPlausibleDurationSeconds) {
        continue;
      }
      // focus_percent is documented above (SessionSummary::focus_ratio,
      // FormatSessionSummaryLine) as always written in [0, 100] -- every
      // line this program itself ever appends stays inside that range by
      // construction (FocusTracker::FocusRatio() is a plain fraction
      // in [0, 1]). But nothing here enforced that on the way back in:
      // a hand-edited or corrupted line with, say, "focus_percent"
      // "999999" is just as finite and fully-consumed as a real one, so
      // it sailed through every check above and straight into
      // weighted_focus_sum -- silently dragging average_focus_percent
      // far outside [0, 100] (and, unlike a NaN, without even the
      // tell-tale "nan" in the printed output to hint something's
      // wrong), the exact same "parses cleanly but isn't a plausible
      // value" gap duration had before kMaxPlausibleDurationSeconds,
      // just unguarded on this sibling field instead.
      if (focus_percent < 0.0 || focus_percent > 100.0) {
        continue;
      }
      // alert_count defaults to 0 for a line with no third comma at all
      // (a log written before this field existed -- see SessionLogStats::
      // total_alert_count's own comment). When present, it gets the same
      // strictness as duration/focus_percent above: a value with
      // trailing garbage, or outside [0, kMaxPlausibleAlertCount],
      // treats the *whole* line as malformed rather than just zeroing
      // this one field -- a corrupted alert_count is no more trustworthy
      // a sign of a clean line than a corrupted duration would be.
      long long alert_count = 0;
      if (third_comma != std::string::npos) {
        const std::string alert_count_field = line.substr(third_comma + 1);
        std::size_t alert_count_consumed = 0;
        const long long parsed_alert_count = std::stoll(alert_count_field, &alert_count_consumed);
        if (alert_count_consumed != alert_count_field.size() || parsed_alert_count < 0 ||
            parsed_alert_count > kMaxPlausibleAlertCount) {
          continue;
        }
        alert_count = parsed_alert_count;
      }
      ++stats.session_count;
      stats.total_duration_seconds += duration;
      weighted_focus_sum += duration * focus_percent;
      stats.total_alert_count += alert_count;
    } catch (const std::exception&) {
      continue;
    }
  }

  if (stats.total_duration_seconds > 0.0) {
    stats.average_focus_percent = weighted_focus_sum / stats.total_duration_seconds;
  }
  if (stats.session_count > 0) {
    stats.average_alert_count = static_cast<double>(stats.total_alert_count) / stats.session_count;
  }
  return stats;
}

// Appends one line (FormatSessionSummaryLine(summary) + "\n") to `path`,
// writing a CSV header first if the file doesn't already have one (so a
// fresh log is self-describing, and an existing one never gets a
// duplicate header). Best-effort: a session's own tracking must never
// crash because logging couldn't open a file (e.g. the containing
// directory doesn't exist), so this returns false instead of throwing.
inline bool AppendSessionSummary(const std::string& path, const SessionSummary& summary) {
  // "Already has a header" is not the same question as "exists" --
  // `--session-log` can legitimately point at a file that already
  // exists but is entirely empty (0 bytes), e.g. one `mktemp` just
  // created, or one left behind by a previous run that crashed right
  // after creating it but before writing anything. Checking existence
  // alone would skip the header write in exactly that case, silently
  // leaving the first (and every later) line of a "self-describing" CSV
  // file with no header at all -- confirmed directly: writing one
  // summary to a pre-touched empty file produced a header-less data
  // line. peek() past EOF on an empty-but-successfully-opened stream is
  // exactly the condition that distinguishes "exists with no content
  // yet" from "exists with at least the header already in it."
  const bool file_already_has_a_header = [&] {
    std::ifstream probe(path);
    return probe.good() && probe.peek() != std::ifstream::traits_type::eof();
  }();

  std::ofstream out(path, std::ios::app);
  if (!out) {
    return false;
  }
  if (!file_already_has_a_header) {
    out << "ended_at,duration_seconds,focus_percent,alert_count\n";
  }
  out << FormatSessionSummaryLine(summary) << "\n";
  return static_cast<bool>(out);
}

// Whether path's own containing directory exists -- the one thing
// AppendSessionSummary's best-effort std::ofstream open above can
// never recover from (a nonexistent directory makes every single
// write attempt fail the same way, every time, not just this one
// occasionally-unwritable file). main.cpp's --dry-run path checks this
// so a bad --session-log directory is caught immediately, the same way
// a bad cascade path or camera index already is, instead of only ever
// showing up silently -- a real session hitting this still just prints
// AppendSessionSummary's own "Warning: failed to write session log"
// and exits normally, by design (see its own comment), which is
// exactly why a dry run needs its own, louder check instead of relying
// on that one. A bare filename with no directory component at all
// (std::filesystem::path::parent_path() returns empty) means "the
// current directory," which always exists, so this returns true for
// that case without ever touching the filesystem.
inline bool SessionLogDirectoryExists(const std::string& path) {
  const std::filesystem::path parent = std::filesystem::path(path).parent_path();
  return parent.empty() || std::filesystem::exists(parent);
}

#endif  // FOCUS_MONITOR_SESSION_LOGGER_H_
