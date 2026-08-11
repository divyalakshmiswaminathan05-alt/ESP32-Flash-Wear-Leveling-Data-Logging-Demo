A lightweight ESP32 Embedded C project that demonstrates wear-aware flash storage management using logical sectors. The system tracks sector usage and erase counts, selects the least-worn available sector for writing, rotates sectors when they become full, and retires sectors after reaching a configurable erase threshold.

🚀 Project Overview

Repeated writes to the same flash region can cause uneven flash wear and eventually reduce storage reliability. This project demonstrates a simple firmware-level approach to distribute writes across multiple logical sectors.

The current implementation is designed as a fast, interactive demonstration for embedded firmware and hackathon use.

<img width="1536" height="1024" alt="image" src="https://github.com/user-attachments/assets/587ec19c-09c0-422a-9577-ab62374d7507" />

Key Features
Wear-aware sector selection
Searches all non-retired sectors.
Selects a sector with sufficient free space.
Prefers the sector with the lowest erase count.
Automatic sector rotation
When no sector has enough space, the least-worn healthy sector is selected for reuse.
Erase count tracking
Each sector maintains an independent erase count.
Sector retirement
A sector is retired when its erase count reaches the configured threshold.
Sequence tracking
Every successful write increments the latest sequence number.
Storage monitoring
Tracks used and free space for every sector.
Interactive console
Allows the wear-leveling mechanism to be demonstrated directly through commands.

💻 Console Commands
Format
format

Resets all logical sector information:

Erase Count = 0
Used        = 0
Retired     = false
Sequence    = 0
Write hexadecimal data
write_hex DE AD BE EF

Example:

WRITE OK
Len: 4
Write using payload length
write 10

Simulates a record with a specified payload length.

Display system status
status

Example output:

========== FLASH WL STATUS ==========

Active Sector     : 2
Latest Sequence   : 18
Total Records     : 18
CRC Errors        : 0
Erase Threshold   : 3

Sector   Erases   Used     Free     State
--------------------------------------------
0        3        0        1024     RETIRED
1        2        1024     0        FULL
2        1        256      768      ACTIVE
3        1        128      896      HEALTHY

=====================================
⚙️ Configuration

The following configuration parameters control the demo:

CONFIG_FLASH_WL_NUM_SECTORS
CONFIG_FLASH_WL_SECTOR_SIZE_WORDS
CONFIG_FLASH_WL_ERASE_THRESHOLD

For a quick demonstration, a low threshold can be used:

FLASH_WL_ERASE_THRESHOLD = 3

This allows sector retirement to be demonstrated without requiring a large number of write cycles.

🧠 Wear-Leveling Algorithm

The sector selection algorithm works as follows:

1. Ignore retired sectors
2. Search for sectors with enough free space
3. Select the sector with the lowest erase count
4. If no sector has enough space:
      → Select the least-worn healthy sector
      → Erase/reset the sector
      → Increment erase count
5. If erase threshold is reached:
      → Retire the sector
      → Select another healthy sector
6. Write the new record
7. Update sequence and statistics
🛠️ Technology Stack
ESP32
Embedded C
ESP-IDF
FreeRTOS
NVS Flash
Console/REPL
Logical flash-sector management
📁 Main Components
app.c
    └── Application initialization

flash_wl_demo.h
    └── Wear-leveling API definitions

flash_wl_demo.c
    └── Sector management
    └── Wear-aware selection
    └── Erase tracking
    └── Sector retirement
    └── Sequence tracking
    └── Status reporting

console commands
    └── format
    └── write
    └── write_hex
    └── status
🎯 Demonstration

A typical demonstration can be performed using:

format
status

write_hex DE AD BE EF
write_hex 11 22 33 44
write_hex AA BB CC DD

status

Continue writing until the current logical sector becomes full. The system then selects another sector based on its erase count.

With a low erase threshold, repeated writes demonstrate:

Healthy → Full → Erased → Reused
                         │
                         ▼
                  Erase Count++
                         │
                         ▼
              Threshold Reached
                         │
                         ▼
                      Retired
🔮 Future Improvements

The current version focuses on the core wear-leveling demonstration. Future versions can add:

CRC32-protected records
Generic payload storage
Persistent metadata
A/B metadata recovery
Power-loss recovery
Persistent erase counters
RAM write batching
Sequence-based recovery
Physical flash-sector management
Flash health statistics
