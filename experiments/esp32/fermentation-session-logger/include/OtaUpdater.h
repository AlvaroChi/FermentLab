#pragma once

#include <Arduino.h>
#include <time.h>

// Automatic firmware update from the GitHub Releases of FermentLab. With a
// private repository a read-only token is needed (set in /settings, kept in
// NVS); without one the check still works while the repository is public.
//
// The check never runs during a session. A new image starts in
// "pending verify" state and is confirmed only once the logger is healthy;
// if it is not confirmed within ten minutes the board restarts and the
// bootloader goes back to the previous firmware.

class OtaUpdater {
 public:
  void begin();

  // Read-only GitHub token; empty = anonymous requests.
  void setToken(const String& token) { token_ = token; }

  // Manual "check now" from the web page; runs at the next service() call.
  void requestCheck();

  // networkReady: station connected and clock valid (TLS checks dates).
  // idle: no session active or pending; safe to reboot.
  void service(bool networkReady, bool idle, bool automaticEnabled);

  // Rollback guard; healthy = web interface reachable.
  void confirmIfHealthy(bool healthy);

  // Stamps the install time of a USB flash once NTP is available.
  void onTimeValid(time_t now);

  bool developmentBuild() const;
  bool checking() const { return checking_; }
  bool manualPending() const { return manualRequested_; }
  bool pendingVerify() const { return pendingVerify_; }
  const String& installMethod() const { return installMethod_; }
  time_t installedAt() const { return installedAt_; }
  const String& previousVersion() const { return previousVersion_; }
  time_t lastCheckAt() const { return lastCheckAt_; }
  const String& lastResult() const { return lastResult_; }
  const String& latestVersion() const { return latestVersion_; }

 private:
  bool runCheck(bool manual);
  void finish(bool success, const String& result);

  bool manualRequested_ = false;
  bool checking_ = false;
  bool pendingVerify_ = false;
  bool networkWasReady_ = false;
  uint32_t nextAutoCheckMs_ = 0;
  String token_;
  String installMethod_;
  time_t installedAt_ = 0;
  String previousVersion_;
  time_t lastCheckAt_ = 0;
  String lastResult_;
  String latestVersion_;
};
