#include <Arduino.h>
#include <stdint.h>
#include <string.h>
#include <stdlib.h>

// ESP32 Flash Wear-Leveling Demo - Wokwi software model
// Logical flash only: this does NOT erase physical ESP32 flash sectors.
#define NUM_SECTORS       4
#define SECTOR_SIZE       1024
#define ERASE_THRESHOLD   3
#define MAX_PAYLOAD       256
#define RECORD_MAGIC      0x574C5231UL  // "WLR1"
#define HEADER_SIZE       12            // magic(4) + seq(4) + len(2) + reserved(2)
#define CRC_SIZE          4
#define MAX_RECORDS       256

struct Sector {
  uint8_t bytes[SECTOR_SIZE];
  uint32_t eraseCount;
  uint32_t writeOffset;
  bool retired;
};

struct RecordIndex {
  uint8_t sector;
  uint16_t offset;
  uint16_t totalSize;
  uint32_t sequence;
  uint16_t payloadLength;
  bool valid;                 // false when the containing sector is erased
};

Sector sectors[NUM_SECTORS];
RecordIndex records[MAX_RECORDS];
uint32_t totalRecords = 0;
uint32_t latestSequence = 0;
uint32_t crcErrors = 0;
int activeSector = -1;

uint32_t crc32(const uint8_t *data, size_t length) {
  uint32_t crc = 0xFFFFFFFFUL;
  for (size_t i = 0; i < length; ++i) {
    crc ^= data[i];
    for (uint8_t bit = 0; bit < 8; ++bit)
      crc = (crc >> 1) ^ ((crc & 1) ? 0xEDB88320UL : 0);
  }
  return crc ^ 0xFFFFFFFFUL;
}

void put16(uint8_t *p, uint16_t v) {
  p[0] = (uint8_t)(v & 0xFF); p[1] = (uint8_t)(v >> 8);
}
void put32(uint8_t *p, uint32_t v) {
  p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16); p[3] = (uint8_t)(v >> 24);
}
uint16_t get16(const uint8_t *p) { return (uint16_t)p[0] | ((uint16_t)p[1] << 8); }
uint32_t get32(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
         ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

uint32_t freeSpace(uint8_t i) {
  return sectors[i].writeOffset >= SECTOR_SIZE ? 0 : SECTOR_SIZE - sectors[i].writeOffset;
}

const char *sectorState(uint8_t i) {
  if (sectors[i].retired) return "RETIRED";
  if ((int)i == activeSector) return "ACTIVE";
  if (freeSpace(i) == 0) return "FULL";
  return "HEALTHY";
}

void resetDemo() {
  for (uint8_t i = 0; i < NUM_SECTORS; ++i) {
    memset(sectors[i].bytes, 0xFF, SECTOR_SIZE);
    sectors[i].eraseCount = 0;
    sectors[i].writeOffset = 0;
    sectors[i].retired = false;
  }
  totalRecords = 0;
  for (uint32_t i = 0; i < MAX_RECORDS; ++i) records[i].valid = false;
  latestSequence = 0;
  crcErrors = 0;
  activeSector = -1;
  Serial.println("Format complete: logical sectors reset.");
}

// Find the least-erased sector with enough room. Ties prefer the first sector.
int findWritableSector(uint32_t needed) {
  int best = -1;
  for (uint8_t i = 0; i < NUM_SECTORS; ++i) {
    if (sectors[i].retired || freeSpace(i) < needed) continue;
    if (best < 0 || sectors[i].eraseCount < sectors[best].eraseCount)
      best = i;
  }
  return best;
}

// If all healthy sectors are full, erase the least-worn one.
// A sector is retired when its next erase would reach the configured threshold.
int eraseLeastWornSector() {
  while (true) {
    int candidate = -1;
    for (uint8_t i = 0; i < NUM_SECTORS; ++i) {
      if (sectors[i].retired) continue;
      if (candidate < 0 || sectors[i].eraseCount < sectors[candidate].eraseCount)
        candidate = i;
    }
    if (candidate < 0) return -1;

    uint32_t nextEraseCount = sectors[candidate].eraseCount + 1;
    if (nextEraseCount >= ERASE_THRESHOLD) {
      sectors[candidate].eraseCount = nextEraseCount;
      sectors[candidate].retired = true;
      Serial.printf("WARNING: Sector %d RETIRED (erase count = %lu)\n",
                    candidate, (unsigned long)sectors[candidate].eraseCount);
      continue; // choose another sector
    }

    // Invalidate the RAM index entries before erasing their sector.
    // The records are no longer present in flash after this operation.
    for (uint32_t i = 0; i < totalRecords; ++i) {
      if (records[i].valid && records[i].sector == candidate) {
        records[i].valid = false;
      }
    }

    // Simulated sector erase: flash bytes return to 0xFF.
    memset(sectors[candidate].bytes, 0xFF, SECTOR_SIZE);
    sectors[candidate].eraseCount = nextEraseCount;
    sectors[candidate].writeOffset = 0;
    Serial.printf("Erased sector %d; erase count = %lu\n",
                  candidate, (unsigned long)sectors[candidate].eraseCount);
    return candidate;
  }
}

bool writeRecord(const uint8_t *payload, uint16_t payloadLength) {
  if (payloadLength > MAX_PAYLOAD) {
    Serial.println("ERROR: payload exceeds 256 bytes."); return false;
  }
  if (totalRecords >= MAX_RECORDS) {
    Serial.println("ERROR: record index full; increase MAX_RECORDS."); return false;
  }

  const uint32_t recordSize = HEADER_SIZE + payloadLength + CRC_SIZE;
  if (recordSize > SECTOR_SIZE) {
    Serial.println("ERROR: record larger than sector."); return false;
  }

  int selected = findWritableSector(recordSize);
  if (selected < 0) selected = eraseLeastWornSector();
  if (selected < 0) {
    Serial.println("ERROR: no healthy sector remains. Storage exhausted.");
    return false;
  }
  if (freeSpace(selected) < recordSize) {
    Serial.println("ERROR: selected sector does not have enough space.");
    return false;
  }

  Sector &s = sectors[selected];
  uint16_t offset = (uint16_t)s.writeOffset;
  uint8_t record[HEADER_SIZE + MAX_PAYLOAD + CRC_SIZE];
  uint32_t sequence = latestSequence + 1;

  put32(record, RECORD_MAGIC);
  put32(record + 4, sequence);
  put16(record + 8, payloadLength);
  put16(record + 10, 0); // reserved/header flags
  if (payloadLength) memcpy(record + HEADER_SIZE, payload, payloadLength);
  uint32_t checksum = crc32(record, HEADER_SIZE + payloadLength);
  put32(record + HEADER_SIZE + payloadLength, checksum);

  // Simulated flash programming: only write into erased (0xFF) bytes.
  for (uint32_t i = 0; i < recordSize; ++i) {
    if ((s.bytes[offset + i] & record[i]) != record[i]) {
      Serial.println("ERROR: flash programming attempted 0-to-1 transition.");
      return false;
    }
  }
  for (uint32_t i = 0; i < recordSize; ++i) s.bytes[offset + i] &= record[i];

  records[totalRecords].sector = (uint8_t)selected;
  records[totalRecords].offset = offset;
  records[totalRecords].totalSize = (uint16_t)recordSize;
  records[totalRecords].sequence = sequence;
  records[totalRecords].payloadLength = payloadLength;
  records[totalRecords].valid = true;

  s.writeOffset += recordSize;
  activeSector = selected;
  latestSequence = sequence;
  totalRecords++;

  Serial.printf("WRITE OK | sector=%d | sequence=%lu | payload=%u | record=%lu bytes | CRC32=0x%08lX\n",
                selected, (unsigned long)sequence, payloadLength,
                (unsigned long)recordSize, (unsigned long)checksum);
  return true;
}

bool verifyRecord(uint32_t index, bool printResult = true) {
  if (index >= totalRecords || !records[index].valid) {
    if (printResult) Serial.printf("Record %lu | SKIPPED (its sector was erased)\n", (unsigned long)index);
    return true; // erased records are obsolete, not CRC failures
  }
  RecordIndex &r = records[index];
  uint8_t *p = sectors[r.sector].bytes + r.offset;
  uint16_t len = get16(p + 8);
  if (get32(p) != RECORD_MAGIC || len != r.payloadLength ||
      get32(p + 4) != r.sequence || (uint32_t)HEADER_SIZE + len + CRC_SIZE != r.totalSize) {
    if (printResult) Serial.printf("VERIFY FAIL: record %lu header invalid\n", (unsigned long)index);
    return false;
  }
  uint32_t stored = get32(p + HEADER_SIZE + len);
  uint32_t calculated = crc32(p, HEADER_SIZE + len);
  bool ok = stored == calculated;
  if (printResult) {
    Serial.printf("Record %lu | sector=%u | seq=%lu | CRC stored=0x%08lX calculated=0x%08lX : %s\n",
                  (unsigned long)index, r.sector, (unsigned long)r.sequence,
                  (unsigned long)stored, (unsigned long)calculated, ok ? "PASS" : "FAIL");
  }
  return ok;
}

void verifyAll() {
  uint32_t failures = 0;
  uint32_t liveRecords = 0;
  for (uint32_t i = 0; i < totalRecords; ++i) {
    if (!records[i].valid) continue;
    liveRecords++;
    if (!verifyRecord(i, true)) failures++;
  }
  crcErrors = failures;
  Serial.printf("Verification complete: %lu live records checked, %lu CRC/header errors.\n",
                (unsigned long)liveRecords, (unsigned long)crcErrors);
}

void printStatus() {
  Serial.println();
  Serial.println("========== FLASH WL STATUS ==========");
  Serial.printf("Active Sector     : %s", activeSector < 0 ? "NONE" : "");
  if (activeSector >= 0) Serial.printf("%d", activeSector);
  Serial.println();
  Serial.printf("Latest Sequence   : %lu\n", (unsigned long)latestSequence);
  uint32_t liveRecords = 0;
  for (uint32_t i = 0; i < totalRecords; ++i) if (records[i].valid) liveRecords++;
  Serial.printf("Total Writes      : %lu\n", (unsigned long)totalRecords);
  Serial.printf("Live Records      : %lu\n", (unsigned long)liveRecords);
  Serial.printf("CRC Errors        : %lu\n", (unsigned long)crcErrors);
  Serial.printf("Erase Threshold   : %u\n\n", ERASE_THRESHOLD);
  Serial.println("Sector  Erases  Used    Free    State");
  Serial.println("----------------------------------------");
  for (uint8_t i = 0; i < NUM_SECTORS; ++i) {
    Serial.printf("%-7u %-7lu %-7lu %-7lu %s\n", i,
                  (unsigned long)sectors[i].eraseCount,
                  (unsigned long)sectors[i].writeOffset,
                  (unsigned long)freeSpace(i), sectorState(i));
  }
  Serial.println("======================================");
  Serial.println();
}

void printHelp() {
  Serial.println("Commands:");
  Serial.println("  format                 Reset all logical sectors and counters");
  Serial.println("  write <length>         Write test payload of length 1..256");
  Serial.println("  write_hex DE AD BE EF  Write supplied hexadecimal bytes");
  Serial.println("  status                 Display sector and system statistics");
  Serial.println("  verify                 Verify CRC32 of every stored record");
  Serial.println("  help                   Show commands");
}

void processCommand(String line) {
  line.trim();
  if (!line.length()) return;
  char buffer[400];
  line.toCharArray(buffer, sizeof(buffer));
  char *argv[32];
  int argc = 0;
  char *token = strtok(buffer, " \t");
  while (token && argc < 32) { argv[argc++] = token; token = strtok(NULL, " \t"); }
  if (!argc) return;

  if (!strcmp(argv[0], "format")) {
    resetDemo();
  } else if (!strcmp(argv[0], "status")) {
    printStatus();
  } else if (!strcmp(argv[0], "help")) {
    printHelp();
  } else if (!strcmp(argv[0], "verify")) {
    verifyAll();
  } else if (!strcmp(argv[0], "write")) {
    if (argc != 2) { Serial.println("Usage: write <length>"); return; }
    long n = strtol(argv[1], NULL, 10);
    if (n < 1 || n > MAX_PAYLOAD) { Serial.println("Length must be 1..256"); return; }
    uint8_t payload[MAX_PAYLOAD];
    for (int i = 0; i < n; ++i) payload[i] = (uint8_t)(i & 0xFF);
    writeRecord(payload, (uint16_t)n);
  } else if (!strcmp(argv[0], "write_hex")) {
    if (argc < 2 || argc > MAX_PAYLOAD + 1) { Serial.println("Usage: write_hex DE AD BE EF"); return; }
    uint8_t payload[MAX_PAYLOAD];
    for (int i = 1; i < argc; ++i) {
      char *end = NULL; long value = strtol(argv[i], &end, 16);
      if (end == argv[i] || *end != '\0' || value < 0 || value > 255) {
        Serial.printf("Invalid hex byte: %s\n", argv[i]); return;
      }
      payload[i - 1] = (uint8_t)value;
    }
    writeRecord(payload, (uint16_t)(argc - 1));
  } else {
    Serial.printf("Unknown command: %s (type help)\n", argv[0]);
  }
}

void setup() {
  Serial.begin(115200);
  delay(300);
  Serial.println("\nESP32 FLASH WEAR-LEVELING & DATA LOGGING DEMO");
  Serial.println("Wokwi logical-flash simulation; no physical flash erase is performed.");
  resetDemo();
  printHelp();
  Serial.print("flash-wl> ");
}

void loop() {
  if (Serial.available()) {
    String command = Serial.readStringUntil('\n');
    processCommand(command);
    Serial.print("flash-wl> ");
  }
}
