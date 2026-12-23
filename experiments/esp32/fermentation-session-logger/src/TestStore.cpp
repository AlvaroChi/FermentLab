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
constexpr uint32_t FILE_VERSION = 0x464C0002;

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

void pastTestPath(uint64_t id, char* out, size_t size) {
  snprintf(out, size, "%s/%llu.bin", Config::PAST_TESTS_DIRECTORY,
           static_cast<unsigned long long>(id));
}

void glassPath(const char* format, size_t glass, char* out, size_t size) {
  snprintf(out, size, format, static_cast<unsigned>(glass + 1));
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

void DoughTest::begin(uint32_t glassIndex, const Recipe& chosen, uint32_t epoch) {
  memset(static_cast<void*>(this), 0, sizeof(*this));
  glass = glassIndex;
  recipe = chosen;
  startEpoch = epoch;
  tracker.reset();
}

bool TestStore::begin(fs::FS& filesystem) {
  filesystem_ = &filesystem;
  for (size_t g = 0; g < Config::MAX_GLASSES; ++g) {
    char path[24];
    glassPath(Config::RECIPE_FILE, g, path, sizeof(path));
    if (!readFile(filesystem, path, recipes_[g])) recipes_[g].setDefault();
  }
  return filesystem.exists(Config::PAST_TESTS_DIRECTORY) ||
         filesystem.mkdir(Config::PAST_TESTS_DIRECTORY);
}

bool TestStore::saveRecipe(size_t glass, const Recipe& recipe) {
  recipes_[glass] = recipe;
  char path[24];
  glassPath(Config::RECIPE_FILE, glass, path, sizeof(path));
  return filesystem_ != nullptr && writeFile(*filesystem_, path, recipe);
}

void TestStore::forgetLabels(size_t glass) {
  recipes_[glass].name[0] = '\0';
  recipes_[glass].notes[0] = '\0';
}

bool TestStore::saveActive(const DoughTest& test) {
  char path[24];
  glassPath(Config::ACTIVE_TEST_FILE, test.glass, path, sizeof(path));
  return filesystem_ != nullptr && writeFile(*filesystem_, path, test);
}

bool TestStore::loadActive(size_t glass, DoughTest& test) const {
  char path[24];
  glassPath(Config::ACTIVE_TEST_FILE, glass, path, sizeof(path));
  return filesystem_ != nullptr && readFile(*filesystem_, path, test) &&
         test.glass == glass;
}

void TestStore::clearActive(size_t glass) {
  char path[24];
  glassPath(Config::ACTIVE_TEST_FILE, glass, path, sizeof(path));
  if (filesystem_ != nullptr && filesystem_->exists(path)) {
    filesystem_->remove(path);
  }
}

void TestStore::setCard(fs::FS* card) {
  card_ = card;
  if (card_ == nullptr) return;
  if (!card_->exists(Config::PAST_TESTS_DIRECTORY) &&
      !card_->mkdir(Config::PAST_TESTS_DIRECTORY)) {
    card_ = nullptr;
    return;
  }
  const std::vector<uint64_t> onCard = idsOn(card_);
  std::unique_ptr<DoughTest> test(new DoughTest);
  for (const uint64_t id : idsOn(filesystem_)) {
    if (std::find(onCard.begin(), onCard.end(), id) != onCard.end()) continue;
    char path[40];
    pastTestPath(id, path, sizeof(path));
    if (readFile(*filesystem_, path, *test)) writeFile(*card_, path, *test);
  }
}

bool TestStore::archive(const DoughTest& test) {
  char path[40];
  if (filesystem_ != nullptr) {
    // Il limite vale solo per la memoria interna: sulla card resta tutto.
    const std::vector<uint64_t> existing = idsOn(filesystem_);
    for (size_t i = Config::PAST_TESTS_MAX - 1; i < existing.size(); ++i) {
      pastTestPath(existing[i], path, sizeof(path));
      filesystem_->remove(path);
    }
  }
  pastTestPath(test.id(), path, sizeof(path));
  const bool inside = filesystem_ != nullptr && writeFile(*filesystem_, path, test);
  const bool onCard = card_ != nullptr && writeFile(*card_, path, test);
  return inside || onCard;
}

bool TestStore::load(uint64_t id, DoughTest& test) const {
  char path[40];
  pastTestPath(id, path, sizeof(path));
  return (filesystem_ != nullptr && readFile(*filesystem_, path, test)) ||
         (card_ != nullptr && readFile(*card_, path, test));
}

bool TestStore::remove(uint64_t id) {
  char path[40];
  pastTestPath(id, path, sizeof(path));
  bool removed = false;
  for (fs::FS* where : {filesystem_, card_}) {
    if (where != nullptr && where->exists(path) && where->remove(path)) {
      removed = true;
    }
  }
  return removed;
}

void TestStore::forEach(
    uint64_t before, size_t limit,
    const std::function<void(const DoughTest&)>& visit) const {
  std::vector<uint64_t> all = idsOn(filesystem_);
  const std::vector<uint64_t> onCard = idsOn(card_);
  all.insert(all.end(), onCard.begin(), onCard.end());
  std::sort(all.begin(), all.end(), std::greater<uint64_t>());
  all.erase(std::unique(all.begin(), all.end()), all.end());
  std::unique_ptr<DoughTest> test(new DoughTest);
  for (const uint64_t id : all) {
    if (before != 0 && id >= before) continue;
    if (limit == 0) break;
    if (!load(id, *test)) continue;
    visit(*test);
    --limit;
  }
}

std::vector<uint64_t> TestStore::idsOn(fs::FS* where) const {
  std::vector<uint64_t> found;
  if (where == nullptr) return found;
  File directory = where->open(Config::PAST_TESTS_DIRECTORY);
  if (!directory || !directory.isDirectory()) return found;
  for (File entry = directory.openNextFile(); entry;
       entry = directory.openNextFile()) {
    const char* name = strrchr(entry.name(), '/');
    name = name == nullptr ? entry.name() : name + 1;
    unsigned long long id = 0;
    if (sscanf(name, "%llu.bin", &id) == 1 && id > 0) {
      found.push_back(static_cast<uint64_t>(id));
    }
    entry.close();
  }
  directory.close();
  std::sort(found.begin(), found.end(), std::greater<uint64_t>());
  return found;
}
