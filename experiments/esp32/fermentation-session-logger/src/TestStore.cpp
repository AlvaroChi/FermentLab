#include "TestStore.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <memory>
#include <type_traits>

#include "Config.h"

namespace {

static_assert(std::is_trivially_copyable<DoughTest>::value,
              "DoughTest viene salvato byte per byte");

// Da cambiare se cambia una delle strutture salvate con la stessa dimensione.
constexpr uint32_t FILE_VERSION = 0x464C0001;

uint32_t checksum(const uint8_t* data, size_t size) {
  uint32_t hash = 2166136261UL;
  for (size_t i = 0; i < size; ++i) hash = (hash ^ data[i]) * 16777619UL;
  return hash;
}

template <typename T>
bool writeFile(fs::FS& filesystem, const char* path, const T& value) {
  File file = filesystem.open(path, FILE_WRITE);
  if (!file) return false;
  const auto* bytes = reinterpret_cast<const uint8_t*>(&value);
  const uint32_t header[] = {FILE_VERSION, sizeof(T), checksum(bytes, sizeof(T))};
  const bool ok =
      file.write(reinterpret_cast<const uint8_t*>(header), sizeof(header)) ==
          sizeof(header) &&
      file.write(bytes, sizeof(T)) == sizeof(T);
  file.close();
  return ok;
}

template <typename T>
bool readFile(fs::FS& filesystem, const char* path, T& value) {
  if (!filesystem.exists(path)) return false;
  File file = filesystem.open(path, FILE_READ);
  if (!file) return false;
  uint32_t header[3] = {};
  auto* bytes = reinterpret_cast<uint8_t*>(&value);
  const bool ok =
      file.read(reinterpret_cast<uint8_t*>(header), sizeof(header)) ==
          sizeof(header) &&
      header[0] == FILE_VERSION && header[1] == sizeof(T) &&
      file.read(bytes, sizeof(T)) == sizeof(T) &&
      header[2] == checksum(bytes, sizeof(T));
  file.close();
  return ok;
}

void pastTestPath(uint32_t id, char* out, size_t size) {
  snprintf(out, size, "%s/%lu.bin", Config::PAST_TESTS_DIRECTORY,
           static_cast<unsigned long>(id));
}

// Copia un testo senza spezzare a meta' una lettera accentata.
void copyText(char* out, size_t size, const char* text) {
  size_t length = strlen(text);
  if (length >= size) {
    length = size - 1;
    while (length > 0 && (text[length] & 0xC0) == 0x80) --length;
  }
  for (size_t i = 0; i < length; ++i) {
    out[i] = static_cast<unsigned char>(text[i]) < 0x20 ? ' ' : text[i];
  }
  out[length] = '\0';
}

bool within(float value, float minimum, float maximum) {
  return std::isfinite(value) && value >= minimum && value <= maximum;
}

}  // namespace

void Recipe::setDefault() {
  memset(this, 0, sizeof(*this));
  strlcpy(yeastType, "fresh", sizeof(yeastType));
  hydrationPct = 65;
  yeastPct = 0.2f;
}

bool Recipe::fromJson(JsonObjectConst source) {
  setDefault();
  copyText(name, sizeof(name), source["nome"] | "");
  copyText(flour, sizeof(flour), source["farina"] | "");
  copyText(notes, sizeof(notes), source["note"] | "");
  const char* type = source["tipo_lievito"] | "";
  if (strcmp(type, "fresh") != 0 && strcmp(type, "dry") != 0 &&
      strcmp(type, "sourdough") != 0 && strcmp(type, "none") != 0) {
    return false;
  }
  strlcpy(yeastType, type, sizeof(yeastType));
  hydrationPct = source["acqua"] | NAN;
  yeastPct = strcmp(type, "none") == 0 ? 0.0f : (source["lievito"] | NAN);
  const float autolyse = source["autolisi"] | 0.0f;
  if (!within(hydrationPct, 0, 200) || !within(yeastPct, 0, 100) ||
      !within(autolyse, 0, 10080)) {
    return false;
  }
  autolyseMin = static_cast<uint16_t>(autolyse);
  return true;
}

void Recipe::toJson(JsonObject target) const {
  target["nome"] = name;
  target["farina"] = flour;
  target["acqua"] = std::round(hydrationPct * 10.0f) / 10.0f;
  target["tipo_lievito"] = yeastType;
  target["lievito"] = std::round(yeastPct * 1000.0f) / 1000.0f;
  target["autolisi"] = autolyseMin;
  target["note"] = notes;
}

void DoughTest::begin(const Recipe& chosen, uint32_t epoch) {
  memset(static_cast<void*>(this), 0, sizeof(*this));
  recipe = chosen;
  startEpoch = epoch;
  tracker.reset();
}

bool TestStore::begin(fs::FS& filesystem) {
  filesystem_ = &filesystem;
  if (!readFile(filesystem, Config::RECIPE_FILE, recipe_)) recipe_.setDefault();
  return filesystem.exists(Config::PAST_TESTS_DIRECTORY) ||
         filesystem.mkdir(Config::PAST_TESTS_DIRECTORY);
}

bool TestStore::saveRecipe(const Recipe& recipe) {
  recipe_ = recipe;
  return filesystem_ != nullptr &&
         writeFile(*filesystem_, Config::RECIPE_FILE, recipe_);
}

bool TestStore::saveActive(const DoughTest& test) {
  return filesystem_ != nullptr &&
         writeFile(*filesystem_, Config::ACTIVE_TEST_FILE, test);
}

bool TestStore::loadActive(DoughTest& test) const {
  return filesystem_ != nullptr &&
         readFile(*filesystem_, Config::ACTIVE_TEST_FILE, test);
}

void TestStore::clearActive() {
  if (filesystem_ != nullptr && filesystem_->exists(Config::ACTIVE_TEST_FILE)) {
    filesystem_->remove(Config::ACTIVE_TEST_FILE);
  }
}

bool TestStore::archive(const DoughTest& test) {
  if (filesystem_ == nullptr) return false;
  const std::vector<uint32_t> existing = ids();
  for (size_t i = Config::PAST_TESTS_MAX - 1; i < existing.size(); ++i) {
    remove(existing[i]);
  }
  char path[40];
  pastTestPath(test.startEpoch, path, sizeof(path));
  return writeFile(*filesystem_, path, test);
}

bool TestStore::load(uint32_t id, DoughTest& test) const {
  char path[40];
  pastTestPath(id, path, sizeof(path));
  return filesystem_ != nullptr && readFile(*filesystem_, path, test);
}

bool TestStore::remove(uint32_t id) {
  char path[40];
  pastTestPath(id, path, sizeof(path));
  return filesystem_ != nullptr && filesystem_->exists(path) &&
         filesystem_->remove(path);
}

void TestStore::forEach(
    const std::function<void(const DoughTest&)>& visit) const {
  std::unique_ptr<DoughTest> test(new DoughTest);
  for (const uint32_t id : ids()) {
    if (load(id, *test)) visit(*test);
  }
}

std::vector<uint32_t> TestStore::ids() const {
  std::vector<uint32_t> found;
  if (filesystem_ == nullptr) return found;
  File directory = filesystem_->open(Config::PAST_TESTS_DIRECTORY);
  if (!directory || !directory.isDirectory()) return found;
  for (File entry = directory.openNextFile(); entry;
       entry = directory.openNextFile()) {
    const char* name = strrchr(entry.name(), '/');
    name = name == nullptr ? entry.name() : name + 1;
    unsigned long id = 0;
    if (sscanf(name, "%lu.bin", &id) == 1 && id > 0) {
      found.push_back(static_cast<uint32_t>(id));
    }
    entry.close();
  }
  directory.close();
  std::sort(found.begin(), found.end(), std::greater<uint32_t>());
  return found;
}
