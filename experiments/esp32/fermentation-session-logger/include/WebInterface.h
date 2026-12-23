#pragma once

#include <Arduino.h>
#include <FS.h>
#include <WebServer.h>

#include <functional>

class ObservableWebServer : public WebServer {
 public:
  explicit ObservableWebServer(uint16_t port) : WebServer(port) {}

  bool listening() { return static_cast<bool>(_server); }
};

// Ogni funzione restituisce il JSON della risposta.
struct WebHandlers {
  // glass = numero del vaso da 1; mask = un bit per vaso.
  std::function<String()> glasses;
  std::function<String(uint32_t glass, const String& body)> saveRecipe;
  std::function<String(uint32_t mask, uint32_t phoneEpoch)> start;
  std::function<String(uint32_t glass)> stop;
  std::function<String(uint64_t before)> pastTests;
  std::function<String(uint64_t id)> pastTest;
  std::function<String(uint64_t id)> deletePastTest;

  std::function<String()> sensors;
  std::function<String(uint32_t glass)> tare;
  std::function<String(uint32_t glass, uint32_t probe)> assignProbe;

  std::function<String(uint32_t phoneEpoch)> setClock;
  std::function<String()> card;
  std::function<File(const String& name)> openCardFile;

  std::function<String()> status;
  std::function<String()> flushQueue;
  std::function<String()> settings;
  std::function<String(const String& body)> saveSettings;
  std::function<String()> checkUpdate;
};

class WebInterface {
 public:
  WebInterface();
  void configure(WebHandlers handlers);
  bool begin();
  void stop();
  void tick();
  bool running();
  bool mdnsReady() const { return mdnsReady_; }

 private:
  using Method = decltype(HTTP_GET);

  void configureRoutes();
  void page(const char* path, const char* html);
  void json(const char* path, Method method, std::function<String()> reply);
  void jsonBody(const char* path, Method method,
                std::function<String(const String&)> reply);
  uint64_t numberArg(const char* name);

  ObservableWebServer server_;
  WebHandlers handlers_;
  bool routesConfigured_ = false;
  bool running_ = false;
  bool mdnsReady_ = false;
  uint32_t nextStartAttemptMs_ = 0;
};
