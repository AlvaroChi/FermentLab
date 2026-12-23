#include "PersistentQueue.h"

#include <algorithm>
#include <cstring>

#include "Config.h"

namespace {

bool parseSegmentId(const char* rawName, uint32_t& id) {
  const char* name = std::strrchr(rawName, '/');
  name = name == nullptr ? rawName : name + 1;
  unsigned long parsed = 0;
  char trailing = '\0';
  if (std::sscanf(name, "queue-%08lu.lp%c", &parsed, &trailing) != 1) {
    return false;
  }
  id = static_cast<uint32_t>(parsed);
  return true;
}

}  // namespace

void PersistentQueue::end() {
  filesystem_ = nullptr;
  pendingRecords_ = 0;
}

bool PersistentQueue::begin(fs::FS& filesystem) {
  pendingRecords_ = 0;
  filesystem_ = &filesystem;
  if (!filesystem_->exists(Config::TELEMETRY_QUEUE_DIRECTORY) &&
      !filesystem_->mkdir(Config::TELEMETRY_QUEUE_DIRECTORY)) {
    end();
    return false;
  }

  // A power loss can leave an empty or partially written segment. Never
  // mutate those files during boot: LittleFS can panic while removing the
  // damaged entry. Keep complete records readable and start appending in a
  // fresh segment after the highest id already present.
  File directory = filesystem_->open(Config::TELEMETRY_QUEUE_DIRECTORY);
  if (!directory || !directory.isDirectory()) {
    end();
    return false;
  }
  bool foundSegment = false;
  uint32_t highestSegmentId = 0;
  uint32_t lowestSegmentId = UINT32_MAX;
  for (File entry = directory.openNextFile(); entry;
       entry = directory.openNextFile()) {
    uint32_t segmentId = 0;
    const bool isSegment =
        !entry.isDirectory() && parseSegmentId(entry.name(), segmentId);
    entry.close();
    if (!isSegment) continue;
    highestSegmentId = std::max(highestSegmentId, segmentId);
    lowestSegmentId = std::min(lowestSegmentId, segmentId);
    foundSegment = true;
    pendingRecords_ += countRecordsInSegment(segmentPath(segmentId));
  }
  directory.close();
  currentSegmentId_ = foundSegment ? highestSegmentId + 1 : 0;
  oldestSegmentId_ = foundSegment ? lowestSegmentId : 0;
  return true;
}

bool PersistentQueue::enqueue(const String& lineProtocol) {
  if (filesystem_ == nullptr || lineProtocol.length() == 0 ||
      lineProtocol.indexOf('\n') >= 0 || lineProtocol.indexOf('\r') >= 0) {
    return false;
  }

  String path = segmentPath(currentSegmentId_);
  File segment = filesystem_->open(path, FILE_APPEND);
  if (!segment) {
    return false;
  }
  const size_t existingBytes = segment.size();
  if (existingBytes > 0 &&
      existingBytes + lineProtocol.length() + 1 >
          Config::TELEMETRY_SEGMENT_MAX_BYTES) {
    segment.close();
    path = segmentPath(++currentSegmentId_);
    segment = filesystem_->open(path, FILE_APPEND);
    if (!segment) {
      return false;
    }
  }
  const size_t written = segment.print(lineProtocol);
  const size_t newlineWritten = segment.write('\n');
  segment.flush();
  segment.close();
  const bool complete =
      written == lineProtocol.length() && newlineWritten == 1;
  if (!complete) {
    ++currentSegmentId_;
  } else {
    ++pendingRecords_;
  }
  return complete;
}

bool PersistentQueue::peekOldest(String& path, size_t& bytes) {
  if (filesystem_ == nullptr || pendingRecords_ == 0) {
    return false;
  }
  // Ids only grow, so there is no need to list the directory: walk forward
  // from the oldest one. A segment without a complete record (cut by a power
  // loss) is skipped, never deleted.
  for (; oldestSegmentId_ <= currentSegmentId_; ++oldestSegmentId_) {
    path = segmentPath(oldestSegmentId_);
    if (!filesystem_->exists(path)) continue;
    bytes = validSegmentBytes(path);
    if (bytes > 0) return true;
  }
  oldestSegmentId_ = currentSegmentId_;
  return false;
}

File PersistentQueue::openForRead(const char* path) const {
  return filesystem_ == nullptr ? File() : filesystem_->open(path, FILE_READ);
}

bool PersistentQueue::remove(const char* path) {
  if (filesystem_ == nullptr || path == nullptr ||
      !String(path).startsWith(Config::TELEMETRY_QUEUE_DIRECTORY)) {
    return false;
  }
  const String currentPath = segmentPath(currentSegmentId_);
  const size_t removedRecords = countRecordsInSegment(path);
  if (!filesystem_->remove(path)) {
    return false;
  }
  pendingRecords_ = removedRecords > pendingRecords_
                        ? 0
                        : pendingRecords_ - removedRecords;
  if (currentPath == path) {
    ++currentSegmentId_;
  }
  return true;
}

size_t PersistentQueue::validSegmentBytes(const String& path) const {
  File file = filesystem_->open(path, FILE_READ);
  if (!file) {
    return 0;
  }
  size_t validSize = 0;
  size_t position = 0;
  uint8_t buffer[256];
  for (size_t n = file.read(buffer, sizeof(buffer)); n > 0;
       n = file.read(buffer, sizeof(buffer))) {
    for (size_t i = 0; i < n; ++i) {
      if (buffer[i] == '\n') validSize = position + i + 1;
    }
    position += n;
  }
  file.close();
  return validSize;
}

size_t PersistentQueue::countRecordsInSegment(const String& path) const {
  File file = filesystem_->open(path, FILE_READ);
  if (!file) {
    return 0;
  }
  size_t records = 0;
  uint8_t buffer[256];
  for (size_t n = file.read(buffer, sizeof(buffer)); n > 0;
       n = file.read(buffer, sizeof(buffer))) {
    records += std::count(buffer, buffer + n, static_cast<uint8_t>('\n'));
  }
  file.close();
  return records;
}

String PersistentQueue::segmentPath(uint32_t id) const {
  char path[64] = {};
  std::snprintf(path, sizeof(path), "%s/queue-%08lu.lp",
                Config::TELEMETRY_QUEUE_DIRECTORY,
                static_cast<unsigned long>(id));
  return String(path);
}
