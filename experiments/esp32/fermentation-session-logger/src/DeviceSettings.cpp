#include "DeviceSettings.h"

#include <ArduinoJson.h>
#include <Preferences.h>

#if __has_include("secrets.h")
#include "secrets.h"
#define FERMENTLAB_HAS_SECRETS 1
#else
#define FERMENTLAB_HAS_SECRETS 0
#endif

namespace {

constexpr char NVS_NAMESPACE[] = "fl-settings";
constexpr char NVS_KEY[] = "cfg";
constexpr uint8_t SCHEMA_VERSION = 1;
constexpr size_t MAX_SSID_LENGTH = 32;
constexpr size_t MAX_PASSWORD_LENGTH = 63;
constexpr size_t MAX_FIELD_LENGTH = 200;

bool placeholder(const String& value) {
  return value.length() == 0 || value.startsWith("YOUR_") ||
         value.indexOf("192.168.x.x") >= 0;
}

#if FERMENTLAB_HAS_SECRETS
String cleanBuildValue(const char* value) {
  String text(value == nullptr ? "" : value);
  text.trim();
  return placeholder(text) ? String() : text;
}
#endif

void profileToJson(JsonObject target, const InfluxProfile& profile,
                   bool includeSecret) {
  target["url"] = profile.url;
  target["org"] = profile.org;
  target["bucket"] = profile.bucket;
  if (includeSecret) {
    target["token"] = profile.token;
  } else {
    target["token_set"] = profile.token.length() > 0;
  }
}

void profileFromJson(JsonObjectConst source, InfluxProfile& profile) {
  profile.url = source["url"] | "";
  profile.token = source["token"] | "";
  profile.org = source["org"] | "";
  profile.bucket = source["bucket"] | "";
}

String reply(bool ok, const String& message) {
  JsonDocument doc;
  doc["ok"] = ok;
  doc["message"] = message;
  String out;
  serializeJson(doc, out);
  return out;
}

bool validUrl(const String& url) {
  return url.length() == 0 ||
         ((url.startsWith("http://") || url.startsWith("https://")) &&
          url.length() <= MAX_FIELD_LENGTH);
}

}  // namespace

bool InfluxProfile::configured() const {
  return url.length() > 0 && token.length() > 0 && org.length() > 0 &&
         bucket.length() > 0;
}

bool DeviceSettings::begin() {
  if (load()) {
    source_ = "nvs";
    return true;
  }
  seedFromBuild();
  return save();
}

bool DeviceSettings::wifiAvailable(size_t index) const {
  return index < MAX_WIFI_NETWORKS && wifiSsid_[index].length() > 0;
}

bool DeviceSettings::anyWifiAvailable() const {
  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    if (wifiAvailable(i)) return true;
  }
  return false;
}

const String& DeviceSettings::homeSsid() const {
  return homeSsid_.length() > 0 ? homeSsid_ : wifiSsid_[0];
}

bool DeviceSettings::load() {
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, true)) return false;
  const String stored = prefs.getString(NVS_KEY, "");
  prefs.end();
  if (stored.length() == 0) return false;

  JsonDocument doc;
  if (deserializeJson(doc, stored) != DeserializationError::Ok) return false;
  if ((doc["v"] | 0) != SCHEMA_VERSION) return false;

  JsonArrayConst wifi = doc["wifi"].as<JsonArrayConst>();
  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    wifiSsid_[i] = "";
    wifiPassword_[i] = "";
    if (i < wifi.size()) {
      wifiSsid_[i] = wifi[i]["ssid"] | "";
      wifiPassword_[i] = wifi[i]["pass"] | "";
    }
  }
  homeSsid_ = doc["home_ssid"] | "";
  profileFromJson(doc["nas"].as<JsonObjectConst>(), nas_);
  profileFromJson(doc["pc"].as<JsonObjectConst>(), pc_);
  otaAutomatic_ = doc["ota_auto"] | true;
  githubToken_ = doc["gh_token"] | "";
  return true;
}

bool DeviceSettings::save() const {
  JsonDocument doc;
  doc["v"] = SCHEMA_VERSION;
  JsonArray wifi = doc["wifi"].to<JsonArray>();
  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    JsonObject network = wifi.add<JsonObject>();
    network["ssid"] = wifiSsid_[i];
    network["pass"] = wifiPassword_[i];
  }
  doc["home_ssid"] = homeSsid_;
  profileToJson(doc["nas"].to<JsonObject>(), nas_, true);
  profileToJson(doc["pc"].to<JsonObject>(), pc_, true);
  doc["ota_auto"] = otaAutomatic_;
  doc["gh_token"] = githubToken_;

  String out;
  serializeJson(doc, out);
  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) return false;
  const bool ok = prefs.putString(NVS_KEY, out) == out.length();
  prefs.end();
  return ok;
}

void DeviceSettings::seedFromBuild() {
  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    wifiSsid_[i] = "";
    wifiPassword_[i] = "";
  }
  nas_ = InfluxProfile();
  pc_ = InfluxProfile();
  homeSsid_ = "";
  otaAutomatic_ = true;
  githubToken_ = "";
  source_ = "empty";

#if FERMENTLAB_HAS_SECRETS
  size_t slot = 0;
  auto addNetwork = [&](const char* ssid, const char* password) {
    const String cleanSsid = cleanBuildValue(ssid);
    if (cleanSsid.length() == 0 || slot >= MAX_WIFI_NETWORKS) return;
    wifiSsid_[slot] = cleanSsid;
    wifiPassword_[slot] = password == nullptr ? "" : password;
    ++slot;
  };
#if defined(WIFI_SSID) && defined(WIFI_PASSWORD)
  addNetwork(WIFI_SSID, WIFI_PASSWORD);
#endif
#if defined(WIFI_SSID_2) && defined(WIFI_PASSWORD_2)
  addNetwork(WIFI_SSID_2, WIFI_PASSWORD_2);
#endif
#if defined(WIFI_SSID_3) && defined(WIFI_PASSWORD_3)
  addNetwork(WIFI_SSID_3, WIFI_PASSWORD_3);
#endif
#if defined(WIFI_SSID_4) && defined(WIFI_PASSWORD_4)
  addNetwork(WIFI_SSID_4, WIFI_PASSWORD_4);
#endif
#if defined(WIFI_SSID_5) && defined(WIFI_PASSWORD_5)
  addNetwork(WIFI_SSID_5, WIFI_PASSWORD_5);
#endif
#if defined(INFLUX_HOME_WIFI_SSID)
  homeSsid_ = cleanBuildValue(INFLUX_HOME_WIFI_SSID);
#endif
#if defined(INFLUX_NAS_URL) && defined(INFLUX_NAS_TOKEN) && \
    defined(INFLUX_NAS_ORG) && defined(INFLUX_NAS_BUCKET)
  nas_.url = cleanBuildValue(INFLUX_NAS_URL);
  nas_.token = cleanBuildValue(INFLUX_NAS_TOKEN);
  nas_.org = cleanBuildValue(INFLUX_NAS_ORG);
  nas_.bucket = cleanBuildValue(INFLUX_NAS_BUCKET);
#endif
#if defined(INFLUX_PC_URL) && defined(INFLUX_PC_TOKEN) && \
    defined(INFLUX_PC_ORG) && defined(INFLUX_PC_BUCKET)
  pc_.url = cleanBuildValue(INFLUX_PC_URL);
  pc_.token = cleanBuildValue(INFLUX_PC_TOKEN);
  pc_.org = cleanBuildValue(INFLUX_PC_ORG);
  pc_.bucket = cleanBuildValue(INFLUX_PC_BUCKET);
#endif
  source_ = "secrets.h";
#endif
}

String DeviceSettings::toPublicJson() const {
  JsonDocument doc;
  doc["ok"] = true;
  JsonArray wifi = doc["wifi"].to<JsonArray>();
  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    JsonObject network = wifi.add<JsonObject>();
    network["ssid"] = wifiSsid_[i];
    network["password_set"] = wifiPassword_[i].length() > 0;
  }
  doc["home_ssid"] = homeSsid_;
  profileToJson(doc["nas"].to<JsonObject>(), nas_, false);
  profileToJson(doc["pc"].to<JsonObject>(), pc_, false);
  doc["ota_auto"] = otaAutomatic_;
  doc["github_token_set"] = githubToken_.length() > 0;
  doc["source"] = source_;
  String out;
  serializeJson(doc, out);
  return out;
}

String DeviceSettings::applyFromJson(const String& body, bool& wifiChanged) {
  wifiChanged = false;
  JsonDocument doc;
  if (deserializeJson(doc, body) != DeserializationError::Ok) {
    return reply(false, "JSON non valido.");
  }

  String newSsid[MAX_WIFI_NETWORKS];
  String newPassword[MAX_WIFI_NETWORKS];
  JsonArrayConst wifi = doc["wifi"].as<JsonArrayConst>();
  const bool wifiProvided = !wifi.isNull();
  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    if (!wifiProvided) {
      // A request without the "wifi" list leaves the networks untouched.
      newSsid[i] = wifiSsid_[i];
      newPassword[i] = wifiPassword_[i];
      continue;
    }
    JsonObjectConst network =
        i < wifi.size() ? wifi[i].as<JsonObjectConst>() : JsonObjectConst();
    String ssid = network["ssid"] | "";
    ssid.trim();
    const String password = network["password"] | "";
    const bool clearPassword = network["clear_password"] | false;
    if (ssid.length() > MAX_SSID_LENGTH) {
      return reply(false, "SSID " + String(i + 1) + " troppo lungo.");
    }
    if (password.length() > MAX_PASSWORD_LENGTH ||
        (password.length() > 0 && password.length() < 8)) {
      return reply(false, "Password Wi-Fi " + String(i + 1) +
                              ": servono da 8 a 63 caratteri.");
    }
    newSsid[i] = ssid;
    if (ssid.length() == 0) {
      newPassword[i] = "";
    } else if (password.length() > 0) {
      newPassword[i] = password;
    } else if (clearPassword) {
      newPassword[i] = "";
    } else {
      // Keep the stored password only if this slot still names the same
      // network; a renamed slot without a password is an open network.
      newPassword[i] = ssid == wifiSsid_[i] ? wifiPassword_[i] : String();
    }
  }

  InfluxProfile newNas = nas_;
  InfluxProfile newPc = pc_;
  const char* names[] = {"nas", "pc"};
  InfluxProfile* targets[] = {&newNas, &newPc};
  for (size_t p = 0; p < 2; ++p) {
    JsonObjectConst source = doc[names[p]].as<JsonObjectConst>();
    if (source.isNull()) continue;
    InfluxProfile& target = *targets[p];
    String url = source["url"] | "";
    url.trim();
    while (url.endsWith("/")) url.remove(url.length() - 1);
    if (!validUrl(url)) {
      return reply(false, String("URL ") + (p == 0 ? "NAS" : "PC") +
                              " non valido: deve iniziare con http://");
    }
    target.url = url;
    target.org = source["org"] | "";
    target.bucket = source["bucket"] | "";
    target.org.trim();
    target.bucket.trim();
    const String token = source["token"] | "";
    if (token.length() > 0) {
      if (token.length() > MAX_FIELD_LENGTH) {
        return reply(false, "Token troppo lungo.");
      }
      target.token = token;
    } else if (source["clear_token"] | false) {
      target.token = "";
    }
  }

  String newGithubToken = doc["github_token"] | "";
  newGithubToken.trim();
  if (newGithubToken.length() > MAX_FIELD_LENGTH) {
    return reply(false, "Token GitHub troppo lungo.");
  }
  for (size_t i = 0; i < newGithubToken.length(); ++i) {
    // The token ends up in an HTTP header: letters, digits and "_" only.
    if (!isalnum(static_cast<unsigned char>(newGithubToken[i])) &&
        newGithubToken[i] != '_') {
      return reply(false, "Token GitHub non valido.");
    }
  }

  String newHome = doc["home_ssid"] | homeSsid_.c_str();
  newHome.trim();

  for (size_t i = 0; i < MAX_WIFI_NETWORKS; ++i) {
    if (newSsid[i] != wifiSsid_[i] || newPassword[i] != wifiPassword_[i]) {
      wifiChanged = true;
    }
    wifiSsid_[i] = newSsid[i];
    wifiPassword_[i] = newPassword[i];
  }
  homeSsid_ = newHome;
  nas_ = newNas;
  pc_ = newPc;
  otaAutomatic_ = doc["ota_auto"] | otaAutomatic_;
  if (newGithubToken.length() > 0) {
    githubToken_ = newGithubToken;
  } else if (doc["clear_github_token"] | false) {
    githubToken_ = "";
  }
  source_ = "nvs";

  if (!save()) {
    return reply(false, "Salvataggio in NVS fallito.");
  }
  return reply(true, wifiChanged ? "Impostazioni salvate. Riconnessione Wi-Fi in corso."
                                 : "Impostazioni salvate.");
}
