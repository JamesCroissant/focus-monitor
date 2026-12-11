#ifndef FOCUS_MONITOR_DISPLAY_FORMAT_H_
#define FOCUS_MONITOR_DISPLAY_FORMAT_H_

#include <cmath>
#include <limits>
#include <sstream>
#include <string>

// Formats text main.cpp shows the user -- the two lines drawn onto each
// frame via cv::putText, plus the camera-resolution line printed once to
// the console at startup. Pulled out as pure string-in/string-out
// functions -- no OpenCV, no camera -- since main.cpp itself has no test
// coverage at all (it can't be exercised without a real camera), and
// this is the one piece of display/reporting logic in it that's
// actually worth getting right independent of that: a wrong second
// count, a mis-scaled percentage, or a wrong resolution readout would be
// a real, if minor, user-visible defect, and previously had no way to
// be caught except by eye.

// "Focused (12s)" / "Not focused (3s)" -- the on-screen status overlay's
// first line.
inline std::string FormatStatusLine(bool focused, int seconds_in_state) {
  std::ostringstream out;
  out << (focused ? "Focused" : "Not focused") << " (" << seconds_in_state << "s)";
  return out.str();
}

// "Focus rate: 87%" -- the second line. focus_ratio is in [0, 1];
// truncates to the nearest whole percent below the true value (87.6%
// reads as "87%", not rounded up to "88%"), matching a common
// progress-display convention of never showing a round number the
// session hasn't actually reached yet.
inline std::string FormatRatioLine(double focus_ratio) {
  std::ostringstream out;
  out << "Focus rate: " << static_cast<int>(focus_ratio * 100) << "%";
  return out.str();
}

// cv::VideoCapture::get(CAP_PROP_FRAME_WIDTH/HEIGHT) returns a double, and
// main.cpp used to cast that straight to int for FormatCameraResolutionLine
// below. A well-behaved backend reports a real pixel count, 0 when the
// property can't be retrieved, or occasionally a negative sentinel like -1
// for "unsupported" -- all perfectly valid, in-range doubles that should
// pass straight through unchanged, same as before this existed. But
// nothing stops a misbehaving backend from reporting a value far outside
// int's range, or NaN, and converting an out-of-range or non-finite double
// to int is undefined behavior, not just a nonsensical-looking number --
// confirmed directly with -fsanitize=float-cast-overflow flagging exactly
// that on a stand-in 1e300 value, the same hazard class (and same fix
// shape) as every other externally-sourced double this project has
// already had to guard before narrowing it (session_logger.h's
// duration_seconds/focus_percent fields, both fixed this same week).
// Falls back to 0 -- the same "can't tell" value a well-behaved backend
// already uses for an unsupported property -- for anything that doesn't
// survive the cast safely.
inline int ClampCameraDimensionPx(double value) {
  if (!std::isfinite(value) || value < static_cast<double>(std::numeric_limits<int>::min()) ||
      value > static_cast<double>(std::numeric_limits<int>::max())) {
    return 0;
  }
  return static_cast<int>(value);
}

// "Camera resolution: 1280x720" -- printed once at startup, after the
// camera is open. cv::VideoCapture::set(CAP_PROP_FRAME_WIDTH/HEIGHT) is
// only a best-effort request to the driver (README's own --width/
// --height documentation already says so): the backend can silently
// grant a different resolution than what was asked for, or ignore the
// request entirely, and until now main.cpp gave the user no way to
// actually find out what it ended up with short of eyeballing the
// preview window. Takes plain ints (the frame size main.cpp actually
// reads back via cv::VideoCapture::get() and ClampCameraDimensionPx()
// above) so this stays exercisable without a camera, the same reason
// FormatStatusLine/FormatRatioLine above take plain values instead of a
// FocusTracker.
inline std::string FormatCameraResolutionLine(int width, int height) {
  std::ostringstream out;
  out << "Camera resolution: " << width << "x" << height;
  return out.str();
}

#endif  // FOCUS_MONITOR_DISPLAY_FORMAT_H_
