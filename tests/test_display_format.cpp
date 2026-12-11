#include <limits>

#include "../src/display_format.h"
#include "test_framework.h"

namespace {

void FormatsFocusedStatusWithSeconds() {
  CHECK(FormatStatusLine(/*focused=*/true, 12) == "Focused (12s)");
}

void FormatsNotFocusedStatusWithSeconds() {
  CHECK(FormatStatusLine(/*focused=*/false, 3) == "Not focused (3s)");
}

void FormatsZeroSecondsInState() {
  CHECK(FormatStatusLine(/*focused=*/true, 0) == "Focused (0s)");
}

// Multi-digit second counts shouldn't be truncated or reformatted --
// a long session's status line should read exactly as the number is.
void FormatsMultiDigitSeconds() {
  CHECK(FormatStatusLine(/*focused=*/false, 12345) == "Not focused (12345s)");
}

void FormatsZeroPercentRatio() {
  CHECK(FormatRatioLine(0.0) == "Focus rate: 0%");
}

void FormatsFullPercentRatio() {
  CHECK(FormatRatioLine(1.0) == "Focus rate: 100%");
}

// Truncates toward the nearest whole percent *below* the true value --
// 87.6% reads as "87%", not rounded up to "88%". This matches the
// convention of never showing a round number the session hasn't
// actually reached yet (same reason a progress bar doesn't round up to
// 100% before the work is actually done).
void TruncatesRatherThanRoundsThePercentage() {
  CHECK(FormatRatioLine(0.876) == "Focus rate: 87%");
  CHECK(FormatRatioLine(0.129) == "Focus rate: 12%");
}

void FormatsCameraResolution() {
  CHECK(FormatCameraResolutionLine(1280, 720) == "Camera resolution: 1280x720");
}

// Not every webcam's default happens to be a "nice" 16:9 size -- a
// non-standard or oddly-cropped resolution (what a driver grants instead
// of what --width/--height asked for, say) should format exactly the
// same way as any other pair of numbers, not trigger any special-casing.
void FormatsAnUnusualResolutionTheSameWay() {
  CHECK(FormatCameraResolutionLine(641, 1) == "Camera resolution: 641x1");
}

void ClampCameraDimensionPxPassesThroughAnOrdinaryValue() {
  CHECK(ClampCameraDimensionPx(720.0) == 720);
}

// cv::VideoCapture::get() returning 0 ("can't retrieve this property") or
// a negative sentinel like -1 ("unsupported") are both real, in-range
// doubles a well-behaved backend can report -- neither is the hazard this
// function exists to catch, so both have to pass through unchanged
// rather than being clamped to some other fallback.
void ClampCameraDimensionPxPassesThroughZeroAndANegativeSentinel() {
  CHECK(ClampCameraDimensionPx(0.0) == 0);
  CHECK(ClampCameraDimensionPx(-1.0) == -1);
}

void ClampCameraDimensionPxFallsBackToZeroForNonFiniteValues() {
  CHECK(ClampCameraDimensionPx(std::numeric_limits<double>::quiet_NaN()) == 0);
  CHECK(ClampCameraDimensionPx(std::numeric_limits<double>::infinity()) == 0);
  CHECK(ClampCameraDimensionPx(-std::numeric_limits<double>::infinity()) == 0);
}

// A value this far outside int's range would overflow static_cast<int>
// -- undefined behavior, not just an unlikely resolution -- if it ever
// reached the plain cast main.cpp used before this function existed.
void ClampCameraDimensionPxFallsBackToZeroForAnImplausiblyLargeValue() {
  CHECK(ClampCameraDimensionPx(1e300) == 0);
  CHECK(ClampCameraDimensionPx(-1e300) == 0);
}

}  // namespace

int main() {
  RUN_TEST(FormatsFocusedStatusWithSeconds);
  RUN_TEST(FormatsNotFocusedStatusWithSeconds);
  RUN_TEST(FormatsZeroSecondsInState);
  RUN_TEST(FormatsMultiDigitSeconds);
  RUN_TEST(FormatsZeroPercentRatio);
  RUN_TEST(FormatsFullPercentRatio);
  RUN_TEST(TruncatesRatherThanRoundsThePercentage);
  RUN_TEST(FormatsCameraResolution);
  RUN_TEST(FormatsAnUnusualResolutionTheSameWay);
  RUN_TEST(ClampCameraDimensionPxPassesThroughAnOrdinaryValue);
  RUN_TEST(ClampCameraDimensionPxPassesThroughZeroAndANegativeSentinel);
  RUN_TEST(ClampCameraDimensionPxFallsBackToZeroForNonFiniteValues);
  RUN_TEST(ClampCameraDimensionPxFallsBackToZeroForAnImplausiblyLargeValue);
  return test_framework::FailureCount() == 0 ? 0 : 1;
}
