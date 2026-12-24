// The game's files on the disc: opened by name, read whole sectors at a time straight into the game's memory. A read is
// carried out at once; the game sees it finished at the next poll (the wait loop's or the vertical blank's), when it
// saw a drive that answers immediately finish.
#pragma once

#include <cstdint>

namespace vs2::game::engine {

// Reads the disc's root directory and polls at every vertical blank. 0, or an error when the disc has no directory.
int32_t disc_mount(uint32_t maxOpenFiles, uint32_t block, uint32_t nodeValue, uint32_t node);
// Every file is in the root directory, the only one the game asks for. Always 0.
int32_t disc_change_directory(uint32_t path);
void disc_vblank(uint32_t argument);

// The handle of the file named by the string at `name`, 0 when there is none.
uint32_t disc_open(uint32_t name, uint32_t directory);
void disc_close(uint32_t handle);
int32_t disc_file_size(uint32_t handle, uint32_t& bytes);
// Reads up to `sectors` sectors from the file's start to `address` (32-byte aligned). Returns the sectors read, 0 while
// another read is pending or when the file is empty, a negative number for a closed handle or a bad address.
int32_t disc_read_file(uint32_t handle, uint32_t sectors, uint32_t address);
int32_t disc_file_status(uint32_t handle);
int32_t disc_file_flag(uint32_t handle);
int32_t disc_wait(uint32_t handle);
int32_t disc_stop(uint32_t handle);
// The file whose read is pending, or 0.
uint32_t disc_pending_file();
uint32_t disc_drive_status();
void disc_shut_down();

}  // namespace vs2::game::engine
