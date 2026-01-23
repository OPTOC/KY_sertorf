#!/bin/sh
python -m esptool \
  --chip esp32c3 \
  -p /dev/ttyACM0 \
  -b 460800 \
  --before default_reset \
  --after no_reset \
  write_flash \
  --flash_mode dio \
  --flash_freq 80m \
  --flash_size keep \
  0x0     build/bootloader/bootloader.bin \
  0xf000  build/partition_table/partition-table.bin \
  0x6c000 build/ota_data_initial.bin \
  0x80000 build/project.bin

