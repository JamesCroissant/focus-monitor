#include <opencv2/opencv.hpp>
#include <opencv2/objdetect.hpp>

#include <chrono>
#include <iomanip>
#include <iostream>
#include <string>
#include <thread>
#include <vector>

#include <cstdlib>

// Set by CMakeLists.txt's target_compile_definitions for the real
// focus_monitor target (from `git rev-parse --short HEAD` at configure
// time); this fallback only matters for some other build of main.cpp
// that doesn't go through this project's own CMakeLists.txt at all.
#ifndef FOCUS_MONITOR_GIT_COMMIT
#define FOCUS_MONITOR_GIT_COMMIT "unknown"
#endif

#include "alert_scheduler.h"
#include "cascade_resolver.h"
#include "config.h"
#include "consecutive_failure_guard.h"
#include "display_availability.h"
#include "display_format.h"
#include "focus_tracker.h"
#include "notifier.h"
#include "session_logger.h"
#include "shutdown_flag.h"

namespace {

template <typename DurationT>
DurationT SecondsToDuration(double seconds) {
  return std::chrono::duration_cast<DurationT>(std::chrono::duration<double>(seconds));
}

// A single empty frame can happen transiently on an otherwise healthy
// camera (a momentary decode hiccup, a buffer underrun); only this many
// in a row, with no real frame in between, is treated as the camera
// having actually disconnected. The threshold itself now comes from
// config.max_consecutive_empty_frames (see its own comment in config.h);
// only the retry delay between attempts is still fixed here. Also
// doubles as the capture loop's cv::waitKey() timeout during a retry
// (see its own call site below), not just a plain sleep duration.
constexpr auto kEmptyFrameRetryDelay = std::chrono::milliseconds(10);

// Distinguishes "the camera actually failed mid-session" from every other
// way main() exits with the loop having run at all ('q'/ESC, a received
// signal) -- those are all equally intentional shutdowns and keep returning
// 0, same as before this existed. A caller that wants to auto-restart
// focus-monitor specifically when the camera disconnects (a systemd unit
// with Restart=on-failure plus SuccessExitStatus, a supervising script,
// ...) has no way to tell the two apart from the exit code alone otherwise.
constexpr int kCameraDisconnectedExitCode = 2;

// Shared by the --help path and the argument-error path, so the two
// never list a different set of flags from each other -- the same risk
// README.md's own CLI-configurability bullet already went stale from
// once, just for this usage string instead of that paragraph.
void PrintUsage(const char* program_name, std::ostream& out) {
  out << "Usage: " << program_name
      << " [cascade_path] [--camera N] [--grace-period SECONDS]"
         " [--alert-delay SECONDS] [--alert-interval SECONDS]"
         " [--session-log PATH] [--no-session-log]"
         " [--min-face-size PX] [--max-face-size PX] [--width PX] [--height PX]"
         " [--scale-factor FACTOR] [--min-neighbors N]"
         " [--max-consecutive-empty-frames N] [--stats] [--dry-run] [--headless]"
         // --version/--help's own ParseArgs branches (and README's flag
         // reference, and its exit-code section just above this file's
         // own kCameraDisconnectedExitCode) already always write these
         // two as "--version/-v" and "--help/-h" -- both short forms are
         // just as real a way to request either one as the long form,
         // so omitting them here was exactly the kind of usage-string
         // staleness this function's own comment above already exists
         // to prevent, just between this string and ParseArgs/README
         // instead of between the --help and argument-error paths.
         " [--config PATH] [--version|-v] [--help|-h]"
      << std::endl;
}

}  // namespace

int main(int argc, char** argv) {
  const std::vector<std::string> raw_args(argv + 1, argv + argc);
  // HOME, not a hardcoded path -- see ParseArgs's own comment on
  // kDefaultConfigFileName for why an unset HOME (home_dir == nullptr)
  // simply skips the default-config lookup rather than being an error.
  const ParseArgsResult parsed = ParseArgs(raw_args, std::getenv("HOME"));
  if (parsed.help_requested) {
    // Requesting help is not an error -- stdout and exit 0, not stderr
    // and exit 1, matching how every other command-line tool treats
    // --help rather than looking like the program just failed.
    PrintUsage(argv[0], std::cout);
    return 0;
  }
  if (parsed.version_requested) {
    // The exact commit this binary was built from (see CMakeLists.txt's
    // own comment), not an invented semantic version -- same stdout/
    // exit-0 treatment as --help just above, for the same reason: a
    // version query is a request this program can always answer, not an
    // error.
    std::cout << "focus-monitor " << FOCUS_MONITOR_GIT_COMMIT << std::endl;
    return 0;
  }
  if (!parsed.ok) {
    std::cerr << "Error: " << parsed.error << std::endl;
    PrintUsage(argv[0], std::cerr);
    return 1;
  }
  const Config& config = parsed.config;

  if (config.show_stats) {
    const auto stats = ReadSessionLogStats(config.session_log_path);
    if (!stats) {
      std::cerr << "No session log found at " << config.session_log_path << std::endl;
      return 1;
    }
    std::cout << "Sessions recorded: " << stats->session_count << std::endl;
    std::cout << "Total tracked time: " << static_cast<long long>(stats->total_duration_seconds)
               << "s" << std::endl;
    std::cout << "Average focus rate: " << std::fixed << std::setprecision(1)
               << stats->average_focus_percent << "%" << std::endl;
    std::cout << "Total alerts: " << stats->total_alert_count << std::endl;
    std::cout << "Average alerts per session: " << std::fixed << std::setprecision(1)
               << stats->average_alert_count << std::endl;
    return 0;
  }

  // Checked before the display check below: loading a cascade file is
  // plain file I/O with no dependency whatsoever on cv::namedWindow()/
  // cv::imshow() or any GUI backend, so there's no reason a missing
  // display should keep this failure hidden behind a less specific
  // "no display available" error. Previously this ran after the display
  // check, which meant a bad cascade path could never be diagnosed (or
  // smoke-tested in CI, which is headless) without a display available
  // first -- confirmed directly: running with an explicitly-wrong
  // cascade path and no display previously printed the display error,
  // never reaching this check at all. Camera opening (further below)
  // stays after the display check -- CI has no camera either, so moving
  // it up would make the no-display smoke test itself unreliable there,
  // unlike this check.
  const auto& default_search_paths = DefaultCascadeSearchPaths();
  const std::string cascade_path = ResolveCascadePath(
      config.cascade_path, std::vector<std::string>(default_search_paths.begin(), default_search_paths.end()));

  cv::CascadeClassifier face_cascade;
  if (!face_cascade.load(cascade_path)) {
    std::cerr << "Failed to load face cascade from: " << cascade_path << std::endl;
    std::cerr << "Pass the path to haarcascade_frontalface_default.xml as an argument."
              << std::endl;
    return 1;
  }

  // cv::namedWindow()/cv::imshow() don't fail this with a catchable C++
  // exception when no display is reachable -- OpenCV's Qt/GTK backend
  // aborts the whole process instead (confirmed directly: Qt's qFatal
  // calls abort(), a signal, not a throw). Exactly what happens running
  // from a systemd unit with no desktop session, or over plain SSH
  // without `-X` -- the same headless deployment this project's own
  // exit-code design already exists to support.
  //
  // Skipped entirely for --dry-run: a dry run's whole point is
  // confirming the cascade and camera are both fine from a plain SSH
  // session with no X forwarding at all, and it never calls
  // cv::namedWindow() (see the dry-run check further below) -- there's
  // nothing for this check to protect in that case. Skipped for
  // --headless for the same underlying reason, just for a real session
  // instead of a one-shot check: see Config::headless's own comment for
  // why requiring a display at all was a real gap, not just a
  // --dry-run-specific one.
  if (!config.dry_run && !config.headless &&
      !DisplayAvailable(std::getenv("DISPLAY"), std::getenv("WAYLAND_DISPLAY"))) {
    std::cerr << "Error: no display available (DISPLAY and WAYLAND_DISPLAY are both unset). "
                 "focus-monitor needs a GUI session to show its preview window."
              << std::endl;
    return 1;
  }

  cv::VideoCapture camera(config.camera_index);
  if (!camera.isOpened()) {
    std::cerr << "Failed to open camera " << config.camera_index << std::endl;
    return 1;
  }
  // 0 means "don't ask" -- cv::VideoCapture::set() is a best-effort
  // request to the backend/driver anyway (it can silently fail or grant
  // a different resolution), so there's nothing to check here; whatever
  // the camera ends up delivering just shows up as the actual frame
  // size downstream.
  if (config.camera_width_px > 0) {
    camera.set(cv::CAP_PROP_FRAME_WIDTH, config.camera_width_px);
  }
  if (config.camera_height_px > 0) {
    camera.set(cv::CAP_PROP_FRAME_HEIGHT, config.camera_height_px);
  }
  // Read back what the camera actually granted, not just what was asked
  // for -- cv::VideoCapture::set() above is best-effort (see its own
  // comment), so --width/--height (or even the camera's own unrequested
  // default) can silently end up as something else entirely. Printed
  // once, unconditionally (not just when --width/--height were passed):
  // the default resolution a user never asked for is just as worth
  // knowing as a requested one that didn't stick.
  std::cout << "[focus-monitor] "
            << FormatCameraResolutionLine(ClampCameraDimensionPx(camera.get(cv::CAP_PROP_FRAME_WIDTH)),
                                           ClampCameraDimensionPx(camera.get(cv::CAP_PROP_FRAME_HEIGHT)))
            << std::endl;

  // The cascade already loaded and the camera already opened above --
  // the two things most likely to actually be wrong with a setup. The
  // --session-log directory is the other real setup problem a dry run
  // can catch early: a real session hitting it only ever prints
  // AppendSessionSummary's own quiet warning and exits normally (by
  // design, so a live session's tracking never crashes over a logging
  // problem), which means a typo'd --session-log directory can go
  // unnoticed for an entire session. Checked here instead, with a
  // dry run's own louder failure, since there's no live session to
  // protect in this mode.
  if (config.dry_run) {
    if (!config.session_log_path.empty() && !SessionLogDirectoryExists(config.session_log_path)) {
      std::cerr << "Dry run: --session-log directory does not exist: " << config.session_log_path
                << std::endl;
      camera.release();
      return 1;
    }
    // Releasing here matches the real run's own camera.release()
    // further below; nothing else this function owns yet (no window,
    // no signal handler) needs undoing, since none of it has been
    // touched.
    std::cout << "[focus-monitor] Dry run OK -- cascade loaded, camera " << config.camera_index
              << " opened successfully"
              << (config.session_log_path.empty() ? "." : ", and --session-log's directory exists.")
              << std::endl;
    std::cout << FormatConfigSummary(config) << std::endl;
    camera.release();
    return 0;
  }

  InstallShutdownSignalHandlers();

  // --headless never creates a window at all -- see Config::headless's
  // own comment -- so window_name only matters for the two GUI calls
  // below it (cv::imshow() at the bottom of the loop, cv::destroyAllWindows()
  // after it), both already skipped in that case too.
  const std::string window_name = "Focus Monitor";
  if (!config.headless) {
    cv::namedWindow(window_name, cv::WINDOW_AUTOSIZE);
  }

  const auto session_start = FocusTracker::Clock::now();
  FocusTracker tracker(session_start, SecondsToDuration<FocusTracker::Clock::duration>(
                                           config.grace_period_seconds));
  AlertScheduler alert_scheduler(
      SecondsToDuration<AlertScheduler::Clock::duration>(config.alert_delay_seconds),
      SecondsToDuration<AlertScheduler::Clock::duration>(config.alert_interval_seconds));
  Notifier notifier;

  cv::Mat frame;
  cv::Mat gray;
  std::vector<cv::Rect> faces;
  ConsecutiveFailureGuard empty_frame_guard(config.max_consecutive_empty_frames);
  bool camera_disconnected = false;
  // Counts every frame AlertScheduler::ShouldAlert() actually returns
  // true on, for this session's own SessionSummary::alert_count (see
  // its own comment in session_logger.h for why this is worth recording
  // separately from focus_ratio).
  int alert_count = 0;
  while (!ShutdownFlag::Instance().Requested()) {
    camera >> frame;
    if (frame.empty()) {
      if (empty_frame_guard.RecordFailure()) {
        std::cerr << "Camera: " << config.max_consecutive_empty_frames
                   << " consecutive empty frames -- giving up" << std::endl;
        camera_disconnected = true;
        break;
      }
      // cv::waitKey(), not std::this_thread::sleep_for(): OpenCV's
      // highgui windows only process their own event queue (X11/Wayland
      // redraws, window-manager pings, and reading a pressed key) when
      // cv::waitKey()/cv::imshow() actually run. A plain sleep_for()
      // here waits the same amount of real time but calls neither, so a
      // run of empty frames -- now stretchable arbitrarily long via
      // --max-consecutive-empty-frames, not just the original ~300ms --
      // left the preview window unresponsive to the window manager and
      // silently dropped any 'q'/ESC pressed during that stretch, not
      // deferred it: cv::waitKey() was never called again until a real
      // frame arrived to read it back. waitKey(ms) already blocks for
      // up to `ms` doing exactly this, so it replaces the delay outright
      // instead of running alongside it.
      //
      // --headless never has a window for cv::waitKey() to process
      // events for in the first place (see Config::headless's own
      // comment), so there's no 'q'/ESC to read either -- a plain
      // sleep_for() here is exactly as good as the real thing, not a
      // workaround for one.
      if (config.headless) {
        std::this_thread::sleep_for(kEmptyFrameRetryDelay);
        continue;
      }
      const int key =
          cv::waitKey(static_cast<int>(kEmptyFrameRetryDelay.count())) & 0xFF;
      if (key == 'q' || key == 27) {
        break;
      }
      continue;
    }
    empty_frame_guard.RecordSuccess();

    cv::cvtColor(frame, gray, cv::COLOR_BGR2GRAY);
    cv::equalizeHist(gray, gray);

    faces.clear();
    // max_face_size_px == 0 means "unbounded" (see config.h's own
    // comment) -- detectMultiScale's maxSize argument means the same
    // thing when passed a default-constructed, zero-area cv::Size(),
    // so 0 maps straight onto that rather than needing its own
    // sentinel-handling here.
    face_cascade.detectMultiScale(
        gray, faces, config.scale_factor, config.min_neighbors, 0,
        cv::Size(config.min_face_size_px, config.min_face_size_px),
        config.max_face_size_px > 0 ? cv::Size(config.max_face_size_px, config.max_face_size_px)
                                     : cv::Size());

    if (!config.headless) {
      for (const auto& face : faces) {
        cv::rectangle(frame, face, cv::Scalar(0, 255, 0), 2);
      }
    }

    const auto now = FocusTracker::Clock::now();
    if (tracker.Update(!faces.empty(), now)) {
      std::cout << "[focus-monitor] "
                << (tracker.focused() ? "Focus regained" : "Focus lost") << std::endl;
    }

    if (alert_scheduler.ShouldAlert(tracker.focused(), tracker.StateChangedAt(), now)) {
      ++alert_count;
      const int unfocused_seconds = static_cast<int>(tracker.SecondsInCurrentState(now));
      notifier.Notify("Focus Monitor", "No face detected for " +
                                            std::to_string(unfocused_seconds) +
                                            "s. Are you still there?");
    }

    // --headless never creates window_name, draws onto frame, or reads a
    // key back -- there's no window for any of the three to mean
    // anything to, and skipping them outright (not just the window
    // itself) avoids spending every frame's CPU time on overlay text and
    // an imshow() call nobody can ever see. Exit for a headless session
    // comes from the same two places as a real run's own Ctrl-C/SIGTERM
    // (ShutdownFlag, checked at the top of this loop) or a camera
    // disconnect (ConsecutiveFailureGuard, above) -- just never from a
    // 'q'/ESC keypress, since there's no window to read one from either.
    if (!config.headless) {
      const std::string status_line =
          FormatStatusLine(tracker.focused(), static_cast<int>(tracker.SecondsInCurrentState(now)));
      cv::putText(frame, status_line, cv::Point(10, 30), cv::FONT_HERSHEY_SIMPLEX, 0.8,
                  tracker.focused() ? cv::Scalar(0, 255, 0) : cv::Scalar(0, 0, 255), 2);

      const std::string ratio_line = FormatRatioLine(tracker.FocusRatio());
      cv::putText(frame, ratio_line, cv::Point(10, 60), cv::FONT_HERSHEY_SIMPLEX, 0.7,
                  cv::Scalar(255, 255, 255), 2);

      cv::imshow(window_name, frame);

      // Exit on 'q' or ESC.
      int key = cv::waitKey(1) & 0xFF;
      if (key == 'q' || key == 27) {
        break;
      }
    }
  }

  if (ShutdownFlag::Instance().Requested()) {
    std::cout << "[focus-monitor] Shutting down (signal received)" << std::endl;
  }

  camera.release();
  // No window was ever created in --headless mode -- skipping this
  // call entirely, not just trusting it to be a harmless no-op, is the
  // same caution DisplayAvailable()'s own comment already gives
  // cv::namedWindow() itself: nothing here has verified that any
  // highgui call is safe to make without a display actually reachable,
  // and this project would rather not find out by calling one anyway.
  if (!config.headless) {
    cv::destroyAllWindows();
  }

  if (!config.session_log_path.empty()) {
    const auto session_end = FocusTracker::Clock::now();
    // Closes out the tracker's own internal time accounting up through
    // the actual end of the session, not just the last frame it happened
    // to process -- otherwise focused_seconds_+unfocused_seconds_ (and
    // so FocusRatio()) covers a slightly shorter window than
    // duration_seconds below, which uses the real wall-clock gap. The
    // gap between them is normally small (one frame's processing time,
    // or up to ~300ms if the session ended via ConsecutiveFailureGuard
    // giving up on the camera), but there's no reason the two numbers in
    // the same logged record should describe different time spans when
    // closing it is this cheap. Passing the tracker's own current
    // focused() state as face_seen is a no-op for the focus state itself
    // (see FocusTracker::Update()'s own logic) -- only the elapsed-time
    // accounting advances.
    tracker.Update(tracker.focused(), session_end);
    const double duration_seconds = std::chrono::duration<double>(session_end - session_start).count();
    const SessionSummary summary{std::chrono::system_clock::now(), duration_seconds,
                                  tracker.FocusRatio(), alert_count};
    if (!AppendSessionSummary(config.session_log_path, summary)) {
      std::cerr << "[focus-monitor] Warning: failed to write session log to "
                << config.session_log_path << std::endl;
    }
  }

  return camera_disconnected ? kCameraDisconnectedExitCode : 0;
}
