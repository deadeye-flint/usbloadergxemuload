#ifndef _BOOTROM_H_
#define _BOOTROM_H_

#include "usbloader/disc.h"

//! Launch a ROM (header->type == TYPE_GAME_ROM) through its GX-family emulator.
//! Looks up the emulator DOL and ROM root via RomConfig, loads the DOL into the
//! homebrew buffer, and passes argv[1]=ROM directory, argv[2]=ROM filename.
//! Returns <0 on failure; on success it does not return (the emulator boots).
int BootROM(struct discHdr *header);

#endif
