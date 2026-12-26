#pragma once

#include <Arduino.h>

// Device settings kept in NVS (Wi-Fi networks, InfluxDB endpoints, OTA).
// Release firmware contains no credentials: they are entered once from the
// /settings page (or from the setup access point) and survive OTA updates.
// A local build with include/secrets.h seeds NVS on its first boot only.

struct InfluxProfile {
  String url;
  String token;
  String org;
  String bucket;

  bool configured() const;
};

class DeviceSettings {
 public:
  static constexpr size_t MAX_WIFI_NETWORKS = 5;

  bool begin();

  size_t wifiSlots() const { return MAX_WIFI_NETWORKS; }
  bool wifiAvailable(size_t index) const;
  bool anyWifiAvailable() const;
  const String& wifiSsid(size_t index) const { return wifiSsid_[index]; }
  const String& wifiPassword(size_t index) const {
    return wifiPassword_[index];
  }

  // SSID on which the NAS profile is preferred; empty means first network.
  const String& homeSsid() const;
  const InfluxProfile& nas() const { return nas_; }
  const InfluxProfile& pc() const { return pc_; }
  bool anyInfluxConfigured() const {
    return nas_.configured() || pc_.configured();
  }

  bool otaAutomatic() const { return otaAutomatic_; }
  const String& githubToken() const { return githubToken_; }
  const char* source() const { return source_; }

  // Web API. Secrets are never returned, only whether they are set.
  String toPublicJson() const;
  // Empty password/token fields keep the stored value. Returns a JSON reply;
  // wifiChanged reports whether the station must reconnect.
  String applyFromJson(const String& body, bool& wifiChanged);

 private:
  bool load();
  bool save() const;
  void seedFromBuild();

  String wifiSsid_[MAX_WIFI_NETWORKS];
  String wifiPassword_[MAX_WIFI_NETWORKS];
  String homeSsid_;
  InfluxProfile nas_;
  InfluxProfile pc_;
  bool otaAutomatic_ = true;
  String githubToken_;
  const char* source_ = "empty";
};
