#pragma once

#include <Arduino.h>
#include <FS.h>

class PersistentQueue {
 public:
  bool begin(fs::FS& filesystem);
  bool enqueue(const String& lineProtocol);
  bool peekOldest(String& path, size_t& bytes) const;
  File openForRead(const char* path) const;
  bool remove(const char* path);
  size_t pendingRecords() const { return pendingRecords_; }

 private:
  size_t validSegmentBytes(const String& path) const;
  size_t countRecordsInSegment(const String& path) const;
  String segmentPath(uint32_t id) const;

  fs::FS* filesystem_ = nullptr;
  uint32_t currentSegmentId_ = 0;
  size_t pendingRecords_ = 0;
};
