#!/bin/bash
set -euo pipefail
if [ -z "${IDF_PATH:-}" ]; then
  echo "请先执行: . \"$HOME/esp/esp-idf/export.sh\""
  exit 1
fi
idf.py set-target esp32s3
idf.py build
mkdir -p out
cp build/bootloader/bootloader.bin out/bootloader.bin
cp build/partition_table/partition-table.bin out/partition-table.bin
cp build/ota_data_initial.bin out/ota_data_initial.bin
cp build/nicemcu_s3_wifi_rebuild.bin out/app.bin
python -m esptool --chip esp32s3 merge_bin -o out/merged_full.bin \
  --flash_mode dio --flash_freq 80m --flash_size 16MB \
  0x0 out/bootloader.bin 0x8000 out/partition-table.bin \
  0xf000 out/ota_data_initial.bin 0x20000 out/app.bin
echo "固件生成：out/merged_full.bin（烧录地址 0x0）"
