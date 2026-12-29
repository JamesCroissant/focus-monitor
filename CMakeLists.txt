cmake_minimum_required(VERSION 3.16)
project(focus_monitor CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT CMAKE_BUILD_TYPE)
  set(CMAKE_BUILD_TYPE Release)
endif()

# Unlike os-practice (this account's other from-scratch project, whose
# Makefile has carried -Wall -Wextra since its very first commit), this
# project had no compiler warnings enabled at all -- not even -Wall --
# despite every one of its own commit messages already treating "no new
# compiler warning" as part of what a change has to verify. Applied
# globally (before any add_executable below) so focus_monitor and every
# test executable get it, not just one target. Confirmed the existing
# codebase (main.cpp, every src/*.h, every tests/*.cpp) already builds
# clean under it -- this is a safety net for future changes, not a fix
# for a warning that already existed.
#
# -Werror turns that safety net into an actual gate: -Wall/-Wextra alone
# only ever get looked at if someone happens to scroll past them in a
# build log, same as before CI's own build step existed to run ctest
# automatically instead of trusting a commit message's own "ran it by
# hand" claim. A future warning should fail the same way a failing test
# already does, not sit there unread.
#
# -Wshadow and -Wpedantic were probed (on top of -Wall/-Wextra) when
# -Werror was added, confirmed clean, and deliberately left out of the
# actual flags at the time -- this adds them for real now that nothing
# stands in the way: -Wshadow catches a local/parameter silently
# shadowing an outer-scope or member variable (a real, recurring class
# of bug elsewhere, not a style nit -- the kind of mistake where the
# code reads as if it's updating one variable while actually creating
# and discarding a second one of the same name), and -Wpedantic flags
# non-standard compiler extensions that would silently stop building
# under a different compiler.
add_compile_options(-Wall -Wextra -Wshadow -Wpedantic -Werror)

find_package(OpenCV REQUIRED)

# focus_monitor's own --version/-v flag reports exactly which commit it
# was built from, not an invented semantic version number this project
# has no established practice of bumping (no CHANGELOG, no release
# tags) -- far more useful for anyone running this via the systemd unit
# in packaging/ to know exactly what's deployed, and much less likely
# to quietly go stale than a hand-maintained version string nobody
# remembers to update. Resolved once, at configure time, not on every
# build -- a `cmake --build` after a fresh commit without rerunning
# `cmake` first will keep reporting the previous commit until the next
# configure, the normal, well-understood tradeoff of this approach
# (regenerating it on every single build would need its own script-based
# step, more machinery than a one-line version string justifies here).
# Falls back to "unknown" rather than failing the configure step
# entirely if git isn't on PATH or this checkout isn't actually a git
# repository (a downloaded source tarball, say) -- a missing version
# string is a far smaller problem than refusing to build at all over it.
find_package(Git QUIET)
set(FOCUS_MONITOR_GIT_COMMIT "unknown")
if(Git_FOUND)
  execute_process(
    COMMAND ${GIT_EXECUTABLE} -C ${CMAKE_CURRENT_SOURCE_DIR} rev-parse --short HEAD
    OUTPUT_VARIABLE FOCUS_MONITOR_GIT_COMMIT_OUTPUT
    OUTPUT_STRIP_TRAILING_WHITESPACE
    ERROR_QUIET
    RESULT_VARIABLE FOCUS_MONITOR_GIT_COMMIT_RESULT)
  if(FOCUS_MONITOR_GIT_COMMIT_RESULT EQUAL 0 AND FOCUS_MONITOR_GIT_COMMIT_OUTPUT)
    set(FOCUS_MONITOR_GIT_COMMIT "${FOCUS_MONITOR_GIT_COMMIT_OUTPUT}")
  endif()
endif()

add_executable(focus_monitor src/main.cpp)
target_compile_definitions(focus_monitor PRIVATE
    FOCUS_MONITOR_GIT_COMMIT="${FOCUS_MONITOR_GIT_COMMIT}")
# SYSTEM, not just PRIVATE: -Werror above means ANY warning now fails
# the build, including one that originates inside a header this project
# doesn't own -- without SYSTEM, a future OpenCV upgrade (CI installs
# whatever libopencv-dev the runner's own package index currently has,
# not a pinned version) emitting so much as one new deprecation warning
# from its own public headers would break this build for a reason
# nothing in this repo caused or can fix by itself. SYSTEM tells the
# compiler to treat OpenCV's headers the same way it already treats the
# C++ standard library's own -- suppressing warnings that originate
# inside them regardless of -Wall/-Wextra/-Werror, while still fully
# enforcing all three against this project's own code.
target_include_directories(focus_monitor SYSTEM PRIVATE ${OpenCV_INCLUDE_DIRS})
target_link_libraries(focus_monitor PRIVATE ${OpenCV_LIBS})

# Nothing before this told CMake this project *has* an install step at
# all -- `cmake --install` on an unmodified checkout just printed "Install
# the project..." and copied nothing, silently. Both packaging/systemd/
# unit samples already assume a real, permanent install location
# (WorkingDirectory/ExecStart pointing at wherever the checkout's own
# build/ directory happens to sit) rather than ever using this; adding it
# doesn't change either unit file's own instructions (a deployer editing
# those paths to match an actual checkout still works exactly as it
# always has), but it's the more conventional way to end up with
# `focus_monitor` on PATH -- `/usr/local/bin` by default, or
# CMAKE_INSTALL_PREFIX -- for anyone who'd rather not keep the whole
# source checkout around just to run the built binary.
#
# Not installing data/haarcascades/ alongside it: cascade_resolver.h's own
# ResolveCascadePath() already falls back, in order, to the real system
# paths opencv-data installs the exact same cascade file to (see its own
# comment) once the project-root-relative "data/..." path it tries first
# doesn't exist -- which is exactly the case the moment this binary runs
# from anywhere other than a checkout of this repo. README's own install
# instructions already require that package for this precise reason, so
# there's no actual gap here left to also copy via this install() call.
install(TARGETS focus_monitor RUNTIME DESTINATION bin)

# FocusTracker/AlertScheduler are plain, dependency-free logic classes (no
# OpenCV, no camera, no I/O), so their tests don't need OpenCV or a test
# framework dependency either -- just a tiny custom harness
# (tests/test_framework.h) and CTest to run them.
enable_testing()

add_executable(focus_tracker_test tests/test_focus_tracker.cpp)
add_test(NAME focus_tracker_test COMMAND focus_tracker_test)

add_executable(alert_scheduler_test tests/test_alert_scheduler.cpp)
add_test(NAME alert_scheduler_test COMMAND alert_scheduler_test)

add_executable(config_test tests/test_config.cpp)
add_test(NAME config_test COMMAND config_test)

add_executable(session_logger_test tests/test_session_logger.cpp)
add_test(NAME session_logger_test COMMAND session_logger_test)

add_executable(notifier_test tests/test_notifier.cpp)
add_test(NAME notifier_test COMMAND notifier_test)

add_executable(shutdown_flag_test tests/test_shutdown_flag.cpp)
add_test(NAME shutdown_flag_test COMMAND shutdown_flag_test)

add_executable(cascade_resolver_test tests/test_cascade_resolver.cpp)
add_test(NAME cascade_resolver_test COMMAND cascade_resolver_test)

add_executable(consecutive_failure_guard_test tests/test_consecutive_failure_guard.cpp)
add_test(NAME consecutive_failure_guard_test COMMAND consecutive_failure_guard_test)

add_executable(display_format_test tests/test_display_format.cpp)
add_test(NAME display_format_test COMMAND display_format_test)

add_executable(display_availability_test tests/test_display_availability.cpp)
add_test(NAME display_availability_test COMMAND display_availability_test)
