#include "WebInterface.h"

#include <ESPmDNS.h>

#include <cstdlib>
#include <utility>

#include "Config.h"
#include "CardPage.h"
#include "GlassesPage.h"
#include "HomePage.h"
#include "SettingsPage.h"
#include "TechPage.h"

namespace {

constexpr size_t MAX_BODY_BYTES = 8 * 1024;

}  // namespace

WebInterface::WebInterface() : server_(Config::WEB_SERVER_PORT) {}

void WebInterface::configure(WebHandlers handlers) {
  handlers_ = std::move(handlers);
}

bool WebInterface::begin() {
  if (running()) {
    return true;
  }

  const uint32_t now = millis();
  if (static_cast<int32_t>(now - nextStartAttemptMs_) < 0) {
    return false;
  }
  nextStartAttemptMs_ = now + Config::WEB_SERVER_RETRY_INTERVAL_MS;

  configureRoutes();
  server_.begin(Config::WEB_SERVER_PORT);
  if (!server_.listening()) {
    running_ = false;
    mdnsReady_ = false;
    return false;
  }

  MDNS.end();
  mdnsReady_ = MDNS.begin(Config::WEB_HOSTNAME);
  if (mdnsReady_) {
    MDNS.addService("http", "tcp", Config::WEB_SERVER_PORT);
  }
  running_ = true;
  return true;
}

void WebInterface::stop() {
  if (!running_ && !server_.listening()) {
    return;
  }
  server_.close();
  MDNS.end();
  running_ = false;
  mdnsReady_ = false;
}

void WebInterface::tick() {
  if (running_ && !server_.listening()) {
    running_ = false;
    mdnsReady_ = false;
    return;
  }
  if (running_) {
    server_.handleClient();
  }
}

bool WebInterface::running() {
  if (running_ && !server_.listening()) {
    running_ = false;
    mdnsReady_ = false;
  }
  return running_;
}

void WebInterface::configureRoutes() {
  if (routesConfigured_) return;
  routesConfigured_ = true;

  page("/", HOME_HTML);
  page("/vasi", GLASSES_HTML);
  page("/card", CARD_HTML);
  page("/settings", SETTINGS_HTML);
  page("/tecnica", TECH_HTML);

  json("/api/vasi", HTTP_GET, handlers_.glasses);
  jsonBody("/api/ricetta", HTTP_PUT, [this](const String& body) {
    return handlers_.saveRecipe(numberArg("vaso"), body);
  });
  json("/api/inizia", HTTP_POST, [this]() {
    return handlers_.start(numberArg("vasi"), numberArg("ora"));
  });
  json("/api/ferma", HTTP_POST,
       [this]() { return handlers_.stop(numberArg("vaso")); });
  json("/api/ora", HTTP_POST,
       [this]() { return handlers_.setClock(numberArg("ora")); });
  json("/api/prove", HTTP_GET,
       [this]() { return handlers_.pastTests(numberArg("prima")); });
  json("/api/prove/una", HTTP_GET,
       [this]() { return handlers_.pastTest(numberArg("id")); });
  json("/api/prove/una", HTTP_DELETE,
       [this]() { return handlers_.deletePastTest(numberArg("id")); });

  json("/api/card", HTTP_GET, handlers_.card);
  server_.on("/api/card/file", HTTP_GET, [this]() {
    const String name = server_.arg("nome");
    File file = handlers_.openCardFile(name);
    if (!file) {
      server_.send(404, "application/json",
                   "{\"ok\":false,\"message\":\"File non trovato.\"}");
      return;
    }
    server_.sendHeader("Cache-Control", "no-store");
    server_.sendHeader("Content-Disposition", "attachment; filename=" + name);
    server_.streamFile(file, "text/csv; charset=utf-8");
    file.close();
  });

  json("/api/sensori", HTTP_GET, handlers_.sensors);
  json("/api/tara", HTTP_POST,
       [this]() { return handlers_.tare(numberArg("vaso")); });
  json("/api/sonda", HTTP_POST, [this]() {
    return handlers_.assignProbe(numberArg("vaso"), numberArg("sonda"));
  });
  json("/api/status", HTTP_GET, handlers_.status);
  json("/api/influx/flush", HTTP_POST, handlers_.flushQueue);
  json("/api/settings", HTTP_GET, handlers_.settings);
  jsonBody("/api/settings", HTTP_PUT, handlers_.saveSettings);
  json("/api/ota/check", HTTP_POST, handlers_.checkUpdate);

  server_.onNotFound([this]() {
    server_.send(404, "application/json", "{\"error\":\"not_found\"}");
  });
}

void WebInterface::page(const char* path, const char* html) {
  server_.on(path, HTTP_GET, [this, html]() {
    server_.sendHeader("Cache-Control", "no-store");
    server_.send_P(200, "text/html; charset=utf-8", html);
  });
}

void WebInterface::json(const char* path, Method method,
                        std::function<String()> reply) {
  server_.on(path, method, [this, reply]() {
    server_.sendHeader("Cache-Control", "no-store");
    server_.send(200, "application/json", reply());
  });
}

void WebInterface::jsonBody(const char* path, Method method,
                            std::function<String(const String&)> reply) {
  server_.on(path, method, [this, reply]() {
    server_.sendHeader("Cache-Control", "no-store");
    const String body = server_.arg("plain");
    if (body.length() == 0 || body.length() > MAX_BODY_BYTES) {
      server_.send(400, "application/json",
                   "{\"ok\":false,\"message\":\"Richiesta non valida.\"}");
      return;
    }
    server_.send(200, "application/json", reply(body));
  });
}

uint64_t WebInterface::numberArg(const char* name) {
  return strtoull(server_.arg(name).c_str(), nullptr, 10);
}
