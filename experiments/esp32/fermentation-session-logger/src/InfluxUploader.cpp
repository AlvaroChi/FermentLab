#include "InfluxUploader.h"

#include <HTTPClient.h>
#include <WiFi.h>

#include <algorithm>
#include <cstring>

#include "Config.h"

namespace {

String urlEncode(const char* value) {
  static constexpr char hex[] = "0123456789ABCDEF";
  String encoded;
  while (*value != '\0') {
    const uint8_t character = static_cast<uint8_t>(*value++);
    const bool unreserved =
        (character >= 'a' && character <= 'z') ||
        (character >= 'A' && character <= 'Z') ||
        (character >= '0' && character <= '9') || character == '-' ||
        character == '_' || character == '.' || character == '~';
    if (unreserved) {
      encoded += static_cast<char>(character);
    } else {
      encoded += '%';
      encoded += hex[character >> 4];
      encoded += hex[character & 0x0F];
    }
  }
  return encoded;
}

String buildWriteEndpoint(const InfluxProfile& profile) {
  String endpoint(profile.url);
  while (endpoint.endsWith("/")) {
    endpoint.remove(endpoint.length() - 1);
  }
  endpoint += "/api/v2/write?org=";
  endpoint += urlEncode(profile.org.c_str());
  endpoint += "&bucket=";
  endpoint += urlEncode(profile.bucket.c_str());
  endpoint += "&precision=s";
  return endpoint;
}

int postToProfile(File& segment, size_t bytes,
                  const InfluxProfile& profile) {
  if (!segment.seek(0)) {
    return 0;
  }

  WiFiClient client;
  HTTPClient http;
  http.setConnectTimeout(Config::INFLUX_HTTP_TIMEOUT_MS);
  http.setTimeout(Config::INFLUX_HTTP_TIMEOUT_MS);
  if (!http.begin(client, buildWriteEndpoint(profile))) {
    return 0;
  }
  http.addHeader("Authorization", String("Token ") + profile.token);
  http.addHeader("Content-Type", "text/plain; charset=utf-8");
  http.addHeader("Accept", "application/json");
  const int httpCode = http.sendRequest("POST", &segment, bytes);
  http.end();
  return httpCode;
}

}  // namespace

void InfluxUploader::begin(PersistentQueue& internal, PersistentQueue& card,
                           const DeviceSettings& settings) {
  queues_[0] = &internal;
  queues_[1] = &card;
  settings_ = &settings;
  retryDelayMs_ = Config::INFLUX_RETRY_INITIAL_MS;
}

void InfluxUploader::forceNextAttempt() {
  nextAttemptMs_ = 0;
}

InfluxUploadEvent InfluxUploader::tick() {
  if (queues_[0] == nullptr || settings_ == nullptr) {
    return InfluxUploadEvent::None;
  }
  if (!configurationAvailable()) {
    if (!configurationWarningEmitted_) {
      configurationWarningEmitted_ = true;
      return InfluxUploadEvent::ConfigurationMissing;
    }
    return InfluxUploadEvent::None;
  }
  if (WiFi.status() != WL_CONNECTED) {
    return InfluxUploadEvent::None;
  }

  const uint32_t now = millis();
  if (static_cast<int32_t>(now - nextAttemptMs_) < 0) {
    return InfluxUploadEvent::None;
  }

  String path;
  size_t bytes = 0;
  PersistentQueue* queue = nullptr;
  for (PersistentQueue* candidate : queues_) {
    if (candidate->peekOldest(path, bytes)) {
      queue = candidate;
      break;
    }
  }
  if (queue == nullptr) {
    return InfluxUploadEvent::None;
  }
  File segment = queue->openForRead(path.c_str());
  if (!segment) {
    scheduleFailure(now);
    lastHttpCode_ = 0;
    return InfluxUploadEvent::Failed;
  }

  const String currentSsid = WiFi.SSID();
  const bool atHome = currentSsid.length() > 0 &&
                      currentSsid == settings_->homeSsid();
  const InfluxProfile& selectedProfile =
      atHome ? settings_->nas() : settings_->pc();
  const InfluxProfile& alternateProfile =
      atHome ? settings_->pc() : settings_->nas();

  lastHttpCode_ = selectedProfile.configured()
                      ? postToProfile(segment, bytes, selectedProfile)
                      : 0;
  bool uploadSucceeded = lastHttpCode_ >= 200 && lastHttpCode_ < 300;
  if (!uploadSucceeded && alternateProfile.configured()) {
    lastHttpCode_ = postToProfile(segment, bytes, alternateProfile);
    uploadSucceeded = lastHttpCode_ >= 200 && lastHttpCode_ < 300;
  }

  segment.close();

  if (uploadSucceeded && queue->remove(path.c_str())) {
    lastUploadedBytes_ = bytes;
    retryDelayMs_ = Config::INFLUX_RETRY_INITIAL_MS;
    nextAttemptMs_ = now + Config::INFLUX_SUCCESS_PAUSE_MS;
    return InfluxUploadEvent::Sent;
  }

  scheduleFailure(now);
  return InfluxUploadEvent::Failed;
}

bool InfluxUploader::configurationAvailable() const {
  return settings_ != nullptr && settings_->anyInfluxConfigured();
}

void InfluxUploader::scheduleFailure(uint32_t now) {
  nextAttemptMs_ = now + retryDelayMs_;
  retryDelayMs_ = std::min(retryDelayMs_ * 2,
                           Config::INFLUX_RETRY_MAX_MS);
}
