#!/usr/bin/env bash
# Download the public manuals used as the spec for this emulator.
# They are not committed. Files land in ./specs/.
set -euo pipefail
mkdir -p specs
cd specs
base=https://www.ikod.se/wp-content/uploads/2020/08
curl -fL -O "$base/MC68000UM.pdf"
curl -fL -O "$base/Amiga_Hardware_Reference_Manual_3rd_Edition.pdf"
curl -fL -O "$base/Amiga_Hardware_Reference_Manual_1989.pdf"
curl -fL -O "$base/ROM_Kernal_Reference_Manual_Exec.pdf"
curl -fL -O "$base/Amiga_ROM_Kernal_Reference_Manual_Libraries_and_Devices_1990.pdf"
curl -fL -O "$base/Amiga_ROM_Kernal_Reference_Includes_and_Autodocs_3rd_Edition.pdf"
echo "Manuals are in specs/ and are gitignored."
