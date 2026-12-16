#pragma once

// Firmware identity. Release builds get FERMENTLAB_FW_VERSION ("1.2.0") and
// FERMENTLAB_FW_BUILD (ISO date) from the GitHub Action that publishes the
// release; local builds are marked "0.0.0-dev" with the compile date.

#ifndef FERMENTLAB_FW_VERSION
#define FERMENTLAB_FW_VERSION "0.0.0-dev"
#endif

#ifndef FERMENTLAB_FW_BUILD
#define FERMENTLAB_FW_BUILD __DATE__ " " __TIME__
#endif

namespace FirmwareInfo {

constexpr char VERSION[] = FERMENTLAB_FW_VERSION;
constexpr char BUILD[] = FERMENTLAB_FW_BUILD;

// Release tags are "logger-v<major>.<minor>.<patch>".
constexpr char RELEASE_TAG_PREFIX[] = "logger-v";
constexpr char GITHUB_REPO[] = "AlvaroChi/FermentLab";

#if defined(FERMENTLAB_BOARD_S3_ZERO)
constexpr char RELEASE_ASSET[] = "fermentlab-logger-esp32s3zero.bin";
#else
constexpr char RELEASE_ASSET[] = "fermentlab-logger-esp32dev.bin";
#endif

}  // namespace FirmwareInfo
