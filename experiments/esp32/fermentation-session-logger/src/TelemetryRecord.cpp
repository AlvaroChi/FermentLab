#include "TelemetryRecord.h"

namespace {

void appendEscapedTag(String& output, const char* value) {
  while (*value != '\0') {
    if (*value == ' ' || *value == ',' || *value == '=' || *value == '\\') {
      output += '\\';
    }
    output += *value++;
  }
}

void appendFloatField(String& output, const char* key, float value,
                      bool& hasField) {
  if (isnan(value) || isinf(value)) {
    return;
  }
  output += hasField ? ',' : ' ';
  output += key;
  output += '=';
  output += String(value, 3);
  hasField = true;
}

void appendIntegerField(String& output, const char* key, uint32_t value,
                        bool& hasField) {
  output += hasField ? ',' : ' ';
  output += key;
  output += '=';
  output += String(value);
  output += 'i';
  hasField = true;
}

void appendStringField(String& output, const char* key, const char* value,
                       bool& hasField) {
  if (*value == '\0') return;
  output += hasField ? ',' : ' ';
  output += key;
  output += "=\"";
  for (; *value != '\0'; ++value) {
    if (*value == '"' || *value == '\\') output += '\\';
    output += *value;
  }
  output += '"';
  hasField = true;
}

}  // namespace

String toInfluxLineProtocol(const TelemetryRecord& record) {
  String line;
  line.reserve(384);
  line += "fermentation_measurement,device_id=";
  appendEscapedTag(line, record.deviceId);
  line += ",session_id=";
  appendEscapedTag(line, record.sessionId);
  line += ",vessel_id=vessel-";
  line += String(record.glass + 1);

  bool hasField = false;
  appendIntegerField(line, "sequence", record.sequence, hasField);
  appendIntegerField(line, "elapsed_ms", record.elapsedMs, hasField);
  appendFloatField(line, "temperature_dough_c", record.doughTemperatureC,
                   hasField);
  appendFloatField(line, "temperature_ambient_c",
                   record.ambientTemperatureC, hasField);
  appendFloatField(line, "humidity_pct", record.humidityPercent, hasField);
  appendFloatField(line, "distance_mm", record.distanceMm, hasField);
  appendFloatField(line, "dough_height_mm", record.doughHeightMm, hasField);
  line += ' ';
  line += String(static_cast<unsigned long>(record.timestamp));
  return line;
}

String recipeToInfluxLineProtocol(const char* deviceId, const DoughTest& test) {
  String line;
  line.reserve(480);
  line += "session_start,device_id=";
  appendEscapedTag(line, deviceId);
  line += ",session_id=";
  appendEscapedTag(line, test.sessionId);
  line += ",vessel_id=vessel-";
  line += String(test.glass + 1);

  bool hasField = false;
  appendStringField(line, "schema", "fermentlab.session.v1", hasField);
  appendStringField(line, "name",
                    test.recipe.name[0] ? test.recipe.name : test.recipe.flour,
                    hasField);
  appendStringField(line, "flours_summary", test.recipe.flour, hasField);
  appendStringField(line, "yeast_type", test.recipe.yeastType, hasField);
  appendStringField(line, "notes", test.recipe.notes, hasField);
  appendFloatField(line, "hydration_pct", test.recipe.hydrationPct, hasField);
  appendFloatField(line, "yeast_pct", test.recipe.yeastPct, hasField);
  appendFloatField(line, "autolyse_min", test.recipe.autolyseMin, hasField);
  line += ' ';
  line += String(static_cast<unsigned long>(test.startEpoch));
  return line;
}
