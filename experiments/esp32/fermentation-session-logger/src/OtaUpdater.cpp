#include "OtaUpdater.h"

#include <ArduinoJson.h>
#include <HTTPClient.h>
#include <Preferences.h>
#include <Update.h>
#include <WiFi.h>
#include <WiFiClientSecure.h>
#include <esp_ota_ops.h>
#include <mbedtls/md.h>

#include <algorithm>
#include <cstring>
#include <memory>

#include "FirmwareInfo.h"
#include "OtaCerts.h"

// The Arduino core confirms a new image at boot unless this returns true; we
// confirm it ourselves in confirmIfHealthy().
extern "C" bool verifyRollbackLater() { return true; }

namespace {

constexpr char NVS_NAMESPACE[] = "fl-fw";
constexpr uint32_t FIRST_AUTO_CHECK_DELAY_MS = 2UL * 60UL * 1000UL;
constexpr uint32_t AUTO_CHECK_INTERVAL_MS = 6UL * 60UL * 60UL * 1000UL;
constexpr uint32_t AUTO_RETRY_INTERVAL_MS = 60UL * 60UL * 1000UL;
constexpr uint32_t CONFIRM_AFTER_MS = 60UL * 1000UL;
constexpr uint32_t ROLLBACK_AFTER_MS = 10UL * 60UL * 1000UL;
constexpr uint32_t HTTP_TIMEOUT_MS = 15000;
constexpr size_t DOWNLOAD_CHUNK_BYTES = 4096;
constexpr int MIN_FIRMWARE_BYTES = 100000;
constexpr char USER_AGENT[] = "FermentLab-logger";

void emitOtaEvent(const char* type, const char* code, const String& detail) {
  Serial.print(F("{\"schema\":\"fermentlab.event.v1\",\"type\":\""));
  Serial.print(type);
  Serial.print(F("\",\"code\":\""));
  Serial.print(code);
  Serial.print(F("\",\"firmware_version\":\""));
  Serial.print(FirmwareInfo::VERSION);
  Serial.print(F("\",\"detail\":\""));
  for (size_t i = 0; i < detail.length(); ++i) {
    const char c = detail[i];
    if (c == '"' || c == '\\') Serial.print('\\');
    Serial.print(c == '\n' ? ' ' : c);
  }
  Serial.println(F("\"}"));
}

bool parseVersion(const char* text, int out[3]) {
  return text != nullptr &&
         sscanf(text, "%d.%d.%d", &out[0], &out[1], &out[2]) == 3;
}

int compareVersions(const int a[3], const int b[3]) {
  for (int i = 0; i < 3; ++i) {
    if (a[i] != b[i]) return a[i] < b[i] ? -1 : 1;
  }
  return 0;
}

String currentBuildId() {
  return String(FirmwareInfo::VERSION) + " " + FirmwareInfo::BUILD;
}

String hostOf(const String& url) {
  if (!url.startsWith("https://")) return String();
  const int end = url.indexOf('/', 8);
  return url.substring(8, end < 0 ? url.length() : end);
}

bool storageHostAllowed(const String& url) {
  return hostOf(url).endsWith(".githubusercontent.com");
}

void prepareClient(WiFiClientSecure& client, HTTPClient& http) {
  client.setCACert(FERMENTLAB_OTA_ROOT_CAS);
  http.setConnectTimeout(HTTP_TIMEOUT_MS);
  http.setTimeout(HTTP_TIMEOUT_MS);
  http.setUserAgent(USER_AGENT);
  http.setFollowRedirects(HTTPC_DISABLE_FOLLOW_REDIRECTS);
}

String toHex(const uint8_t* data, size_t length) {
  static constexpr char digits[] = "0123456789abcdef";
  String out;
  out.reserve(length * 2);
  for (size_t i = 0; i < length; ++i) {
    out += digits[data[i] >> 4];
    out += digits[data[i] & 0x0F];
  }
  return out;
}

struct ReleaseCandidate {
  String tag;
  String version;
  String url;
  String sha256;
  int size = 0;
};

}  // namespace

void OtaUpdater::begin() {
  const esp_partition_t* running = esp_ota_get_running_partition();
  esp_ota_img_states_t state;
  pendingVerify_ = running != nullptr &&
                   esp_ota_get_state_partition(running, &state) == ESP_OK &&
                   state == ESP_OTA_IMG_PENDING_VERIFY;

  Preferences prefs;
  if (!prefs.begin(NVS_NAMESPACE, false)) {
    installMethod_ = "sconosciuto";
    return;
  }
  const String buildId = currentBuildId();
  const String pendingTo = prefs.getString("pend_to", "");
  if (prefs.getString("ver_id", "") != buildId) {
    if (pendingTo == FirmwareInfo::VERSION) {
      installMethod_ = "ota";
      installedAt_ = static_cast<time_t>(prefs.getULong("pend_at", 0));
      previousVersion_ = prefs.getString("pend_from", "");
    } else {
      installMethod_ = "usb";
      installedAt_ = 0;
      previousVersion_ = prefs.getString("ver", "");
    }
    prefs.putString("ver_id", buildId);
    prefs.putString("ver", FirmwareInfo::VERSION);
    prefs.putString("method", installMethod_);
    prefs.putULong("at", static_cast<uint32_t>(installedAt_));
    prefs.putString("prev", previousVersion_);
    prefs.remove("pend_to");
    prefs.remove("pend_from");
    prefs.remove("pend_at");
    emitOtaEvent("status", "FIRMWARE_INSTALLED",
                 installMethod_ + " da " +
                     (previousVersion_.length() ? previousVersion_
                                                : String("?")));
  } else {
    installMethod_ = prefs.getString("method", "usb");
    installedAt_ = static_cast<time_t>(prefs.getULong("at", 0));
    previousVersion_ = prefs.getString("prev", "");
    if (pendingTo.length() > 0) {
      lastResult_ = "Aggiornamento a " + pendingTo +
                    " non applicato: ripristinata la versione precedente.";
      prefs.remove("pend_to");
      prefs.remove("pend_from");
      prefs.remove("pend_at");
      emitOtaEvent("error", "OTA_ROLLED_BACK", pendingTo);
    }
  }
  prefs.end();
}

bool OtaUpdater::developmentBuild() const {
  return String(FirmwareInfo::VERSION).endsWith("-dev");
}

void OtaUpdater::requestCheck() { manualRequested_ = true; }

void OtaUpdater::onTimeValid(time_t now) {
  if (installedAt_ != 0 || installMethod_ != "usb") return;
  installedAt_ = now;
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putULong("at", static_cast<uint32_t>(now));
    prefs.end();
  }
}

void OtaUpdater::confirmIfHealthy(bool healthy) {
  if (!pendingVerify_) return;
  const uint32_t uptime = millis();
  if (healthy && uptime >= CONFIRM_AFTER_MS) {
    if (esp_ota_mark_app_valid_cancel_rollback() == ESP_OK) {
      emitOtaEvent("status", "OTA_CONFIRMED", FirmwareInfo::VERSION);
    }
    pendingVerify_ = false;
    return;
  }
  if (uptime >= ROLLBACK_AFTER_MS) {
    emitOtaEvent("error", "OTA_NOT_HEALTHY_ROLLBACK", FirmwareInfo::VERSION);
    delay(200);
    esp_ota_mark_app_invalid_rollback_and_reboot();
    ESP.restart();
  }
}

void OtaUpdater::service(bool networkReady, bool idle, bool automaticEnabled) {
  const uint32_t now = millis();
  if (networkReady && !networkWasReady_ && nextAutoCheckMs_ == 0) {
    nextAutoCheckMs_ = now + FIRST_AUTO_CHECK_DELAY_MS;
  }
  networkWasReady_ = networkReady;

  if (manualRequested_) {
    manualRequested_ = false;
    if (!idle) {
      finish(false, "Non eseguito: sessione attiva. Riprova dopo lo STOP.");
      return;
    }
    if (!networkReady) {
      finish(false, "Non eseguito: serve Wi-Fi di casa e orologio sincronizzato.");
      return;
    }
    runCheck(true);
    return;
  }

  if (!automaticEnabled || developmentBuild() || !networkReady || !idle ||
      nextAutoCheckMs_ == 0 ||
      static_cast<int32_t>(now - nextAutoCheckMs_) < 0) {
    return;
  }
  const bool ok = runCheck(false);
  nextAutoCheckMs_ =
      millis() + (ok ? AUTO_CHECK_INTERVAL_MS : AUTO_RETRY_INTERVAL_MS);
}

void OtaUpdater::finish(bool success, const String& result) {
  lastResult_ = result;
  lastCheckAt_ = time(nullptr);
  checking_ = false;
  emitOtaEvent(success ? "status" : "error",
               success ? "OTA_CHECK_DONE" : "OTA_CHECK_FAILED", result);
}

bool OtaUpdater::runCheck(bool manual) {
  checking_ = true;
  emitOtaEvent("status", manual ? "OTA_CHECK_MANUAL" : "OTA_CHECK_AUTO",
               FirmwareInfo::RELEASE_ASSET);

  int current[3] = {0, 0, 0};
  parseVersion(FirmwareInfo::VERSION, current);

  // 1. Newest published logger release that carries the asset for this board.
  ReleaseCandidate best;
  int bestVersion[3] = {0, 0, 0};
  {
    WiFiClientSecure client;
    HTTPClient http;
    prepareClient(client, http);
    http.useHTTP10(true);  // no chunked encoding: the JSON is streamed
    const String url = String("https://api.github.com/repos/") +
                       FirmwareInfo::GITHUB_REPO + "/releases?per_page=10";
    if (!http.begin(client, url)) {
      finish(false, "GitHub: richiesta non avviata.");
      return false;
    }
    http.addHeader("Accept", "application/vnd.github+json");
    http.addHeader("X-GitHub-Api-Version", "2022-11-28");
    if (token_.length()) http.addHeader("Authorization", "Bearer " + token_);
    const int code = http.GET();
    if (code != 200) {
      http.end();
      String why = "GitHub API HTTP " + String(code);
      if (code < 0) {
        why = "GitHub non raggiungibile: " + HTTPClient::errorToString(code);
      } else if (code == 401) {
        why = "Token GitHub scaduto o sbagliato.";
      } else if (code == 404) {
        why = token_.length() == 0
                  ? "Repo privato: serve il token GitHub."
                  : "Il token GitHub non vede il repo FermentLab.";
      }
      finish(false, why);
      return false;
    }

    JsonDocument filter;
    JsonObject item = filter.add<JsonObject>();
    item["tag_name"] = true;
    item["draft"] = true;
    item["prerelease"] = true;
    JsonObject asset = item["assets"].add<JsonObject>();
    asset["name"] = true;
    asset["url"] = true;
    asset["size"] = true;
    asset["digest"] = true;

    JsonDocument releases;
    const DeserializationError error = deserializeJson(
        releases, http.getStream(), DeserializationOption::Filter(filter));
    http.end();
    if (error) {
      finish(false, String("Risposta GitHub non leggibile: ") + error.c_str());
      return false;
    }

    const size_t prefixLength = std::strlen(FirmwareInfo::RELEASE_TAG_PREFIX);
    for (JsonVariantConst release : releases.as<JsonArrayConst>()) {
      if (release["draft"] | false) continue;
      if (release["prerelease"] | false) continue;
      const char* tag = release["tag_name"] | "";
      if (std::strncmp(tag, FirmwareInfo::RELEASE_TAG_PREFIX, prefixLength) !=
          0) {
        continue;
      }
      int version[3];
      if (!parseVersion(tag + prefixLength, version)) continue;
      if (best.tag.length() > 0 && compareVersions(version, bestVersion) <= 0) {
        continue;
      }
      for (JsonVariantConst file : release["assets"].as<JsonArrayConst>()) {
        if (std::strcmp(file["name"] | "", FirmwareInfo::RELEASE_ASSET) != 0) {
          continue;
        }
        best.tag = tag;
        best.version = tag + prefixLength;
        best.url = file["url"] | "";
        best.size = file["size"] | 0;
        String digest = file["digest"] | "";
        best.sha256 = digest.startsWith("sha256:") ? digest.substring(7)
                                                   : String();
        memcpy(bestVersion, version, sizeof(version));
        break;
      }
    }
  }

  if (best.tag.length() == 0) {
    finish(true, String("Nessuna release con ") + FirmwareInfo::RELEASE_ASSET +
                     ".");
    return true;
  }
  latestVersion_ = best.version;
  if (compareVersions(bestVersion, current) <= 0) {
    finish(true, "Aggiornato: ultima release " + best.version + ".");
    return true;
  }

  emitOtaEvent("status", "OTA_DOWNLOADING", best.tag);

  // 2. The API answers 302 towards the release storage host. The token goes
  //    only to api.github.com, never to the storage.
  String location;
  {
    WiFiClientSecure client;
    HTTPClient http;
    prepareClient(client, http);
    const char* keys[] = {"Location"};
    http.collectHeaders(keys, 1);
    if (!http.begin(client, best.url)) {
      finish(false, "Download non avviato.");
      return false;
    }
    http.addHeader("Accept", "application/octet-stream");
    if (token_.length()) http.addHeader("Authorization", "Bearer " + token_);
    const int code = http.GET();
    if (code >= 300 && code < 400) location = http.header("Location");
    http.end();
    if (code < 300 || code >= 400) {
      finish(false, "Asset HTTP " + String(code));
      return false;
    }
    if (!storageHostAllowed(location)) {
      finish(false, "Redirect verso host non ammesso: " + hostOf(location));
      return false;
    }
  }

  // 3. Stream into the inactive OTA slot, hashing on the way.
  WiFiClientSecure client;
  HTTPClient http;
  prepareClient(client, http);
  if (!http.begin(client, location)) {
    finish(false, "Download non avviato.");
    return false;
  }
  const int code = http.GET();
  if (code != 200) {
    http.end();
    finish(false, "Download HTTP " + String(code));
    return false;
  }
  const int length = http.getSize();
  if (length < MIN_FIRMWARE_BYTES || (best.size > 0 && length != best.size)) {
    http.end();
    finish(false, "Dimensione firmware non valida: " + String(length) + " B");
    return false;
  }
  if (!Update.begin(static_cast<size_t>(length), U_FLASH)) {
    const String why = Update.errorString();
    http.end();
    finish(false, "Spazio OTA insufficiente (" + String(length) + " B): " + why);
    return false;
  }

  std::unique_ptr<uint8_t[]> buffer(new uint8_t[DOWNLOAD_CHUNK_BYTES]);
  mbedtls_md_context_t sha;
  mbedtls_md_init(&sha);
  mbedtls_md_setup(&sha, mbedtls_md_info_from_type(MBEDTLS_MD_SHA256), 0);
  mbedtls_md_starts(&sha);

  auto* stream = http.getStreamPtr();
  size_t written = 0;
  uint32_t lastDataMs = millis();
  bool streamError = false;
  while (written < static_cast<size_t>(length)) {
    const size_t available = stream->available();
    if (available == 0) {
      if (millis() - lastDataMs > HTTP_TIMEOUT_MS || !http.connected()) {
        streamError = true;
        break;
      }
      delay(2);
      continue;
    }
    const size_t wanted =
        std::min(available,
                 std::min(DOWNLOAD_CHUNK_BYTES,
                          static_cast<size_t>(length) - written));
    const size_t got = stream->readBytes(buffer.get(), wanted);
    if (got == 0) continue;
    if (Update.write(buffer.get(), got) != got) {
      streamError = true;
      break;
    }
    mbedtls_md_update(&sha, buffer.get(), got);
    written += got;
    lastDataMs = millis();
  }
  http.end();

  uint8_t digest[32];
  mbedtls_md_finish(&sha, digest);
  mbedtls_md_free(&sha);

  if (streamError || written != static_cast<size_t>(length)) {
    Update.abort();
    finish(false, "Download interrotto: " + String(written) + " di " +
                      String(length) + " B. " + Update.errorString());
    return false;
  }
  if (best.sha256.length() > 0 && !best.sha256.equalsIgnoreCase(toHex(digest, 32))) {
    Update.abort();
    finish(false, "SHA-256 del firmware non corrisponde: scartato.");
    return false;
  }
  if (!Update.end(true)) {
    finish(false, String("Immagine non valida: ") + Update.errorString());
    return false;
  }

  // 4. Remember what is being installed, then reboot into it.
  Preferences prefs;
  if (prefs.begin(NVS_NAMESPACE, false)) {
    prefs.putString("pend_to", best.version);
    prefs.putString("pend_from", FirmwareInfo::VERSION);
    prefs.putULong("pend_at", static_cast<uint32_t>(time(nullptr)));
    prefs.end();
  }
  finish(true, "Installato " + best.version + ": riavvio.");
  delay(500);
  ESP.restart();
  return true;
}
