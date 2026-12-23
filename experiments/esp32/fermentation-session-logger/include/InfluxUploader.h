#pragma once

#include <Arduino.h>

#include "DeviceSettings.h"
#include "PersistentQueue.h"

enum class InfluxUploadEvent : uint8_t {
  None,
  Sent,
  Failed,
  ConfigurationMissing,
};

class InfluxUploader {
 public:
  // Svuota prima la coda interna, poi quella sulla card.
  void begin(PersistentQueue& internal, PersistentQueue& card,
             const DeviceSettings& settings);
  InfluxUploadEvent tick();
  void forceNextAttempt();
  int lastHttpCode() const { return lastHttpCode_; }
  size_t lastUploadedBytes() const { return lastUploadedBytes_; }

 private:
  bool configurationAvailable() const;
  void scheduleFailure(uint32_t now);

  PersistentQueue* queues_[2] = {};
  const DeviceSettings* settings_ = nullptr;
  uint32_t nextAttemptMs_ = 0;
  uint32_t retryDelayMs_ = 0;
  int lastHttpCode_ = 0;
  size_t lastUploadedBytes_ = 0;
  bool configurationWarningEmitted_ = false;
};
